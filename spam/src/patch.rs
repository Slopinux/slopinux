//! Unified diffs for the build system's patches (Stage 8 #11 part 2, D-129),
//! written from the POSIX `diff -u` description, the GNU diffutils manual's
//! "Unified Format" and git's documented `diff --git` extended headers.
//!
//! Parsing has no filesystem access and borrows from the patch text. The owners'
//! rules (2026-12-07): a hunk applies only at its stated line numbers with every
//! context line equal (no offset, no fuzz); a patch may change, create and delete
//! text files, never rename them, change modes or carry binary data; exactly one
//! leading path component is stripped from every name. Everything else that is not
//! understood is refused (D-129 lists each choice).
use crate::package::valid_path;
use alloc::collections::BTreeSet;
use alloc::format;
use alloc::vec::Vec;

/// The largest patch.
pub const MAX_PATCH: usize = 4 * 1024 * 1024;
/// The longest line, its line feed included.
pub const MAX_LINE: usize = 64 * 1024;
/// Files in one patch.
pub const MAX_FILES: usize = 1024;
/// Hunks in one patch, all files together.
pub const MAX_HUNKS: usize = 65536;
/// Digits in a hunk header's line number or count.
const MAX_DIGITS: usize = 9;
const DEV_NULL: &str = "/dev/null";
const NO_NEWLINE: &str = "\\ No newline at end of file\n";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ErrorKind {
    /// The patch, a line, a number, the files or the hunks exceed their limit.
    Limit,
    /// A NUL byte: binary data.
    Binary,
    /// Not UTF-8.
    Encoding,
    /// The last line does not end with a line feed.
    Unterminated,
    /// No file in the patch.
    Empty,
    /// A line that is not part of a diff: text before, between or after the
    /// files (an e-mail header, a description, a trailer).
    Garbage,
    /// A `---` line not followed by `+++`, or a name that is empty, ends with a
    /// space or is quoted.
    Header,
    /// A name that is absolute or is not a canonical relative path after one
    /// leading component is stripped.
    Path,
    /// Old and new names differ: a rename or copy.
    Rename,
    /// Both names are `/dev/null`.
    DevNull,
    /// A binary patch, a mode change, a rename, copy or similarity header, or a
    /// git mode other than a regular file's 100644 or 100755.
    Unsupported,
    /// A `diff --git` section that is malformed or disagrees with its `---` and
    /// `+++` lines (names, creation, deletion).
    GitHeader,
    /// A malformed `@@ -l,s +l,s @@` line, or a hunk that changes nothing.
    HunkHeader,
    /// A hunk line that is not context, removal or addition, or a hunk with more
    /// or fewer lines than its header states.
    Hunk,
    /// A misplaced or malformed `\ No newline at end of file`, or lines after one.
    NoNewline,
    /// Hunks that overlap, are out of order, or whose new line numbers disagree
    /// with the old ones and the earlier hunks (no offsets).
    Order,
    /// A creation with old lines or more than one hunk, or a deletion that adds lines.
    Change,
    /// The same file twice in one patch.
    Duplicate,
    /// A file without any hunk.
    NoHunks,
}

/// A refusal and the 1-based line of the patch where it was found.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Error {
    pub kind: ErrorKind,
    pub line: usize,
}

/// One hunk line; the text keeps its line feed unless it was marked
/// `\ No newline at end of file`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Line<'a> {
    Context(&'a str),
    Remove(&'a str),
    Add(&'a str),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Hunk<'a> {
    pub old_start: usize,
    pub old_count: usize,
    pub new_start: usize,
    pub new_count: usize,
    pub lines: Vec<Line<'a>>,
    /// The patch line of the `@@` header.
    pub line: usize,
}
impl Hunk<'_> {
    /// Old lines before the hunk (a zero count names the line after which it applies).
    pub fn old_position(&self) -> usize {
        if self.old_count == 0 {
            self.old_start
        } else {
            self.old_start - 1
        }
    }
    fn new_position(&self) -> usize {
        if self.new_count == 0 {
            self.new_start
        } else {
            self.new_start - 1
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Change {
    Modify,
    /// A new file; its permission bits (0o644, or git's `new file mode`).
    Create(u32),
    Delete,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FilePatch<'a> {
    /// The path in the tree, one leading component stripped.
    pub path: &'a str,
    pub change: Change,
    pub hunks: Vec<Hunk<'a>>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Patch<'a> {
    pub files: Vec<FilePatch<'a>>,
}

struct Cursor<'a> {
    rest: &'a str,
    /// The 1-based number of the next line.
    line: usize,
}
impl<'a> Cursor<'a> {
    fn peek(&self) -> Option<&'a str> {
        if self.rest.is_empty() {
            return None;
        }
        Some(self.rest.find('\n').map_or(self.rest, |n| &self.rest[..=n]))
    }
    fn next(&mut self) -> Option<&'a str> {
        let line = self.peek()?;
        self.rest = &self.rest[line.len()..];
        self.line += 1;
        Some(line)
    }
    fn fail(&self, kind: ErrorKind) -> Error {
        Error { kind, line: self.line }
    }
    /// The error for the line just consumed.
    fn back(&self, kind: ErrorKind) -> Error {
        Error { kind, line: self.line - 1 }
    }
}

fn number(text: &str) -> Option<usize> {
    if text.is_empty() || text.len() > MAX_DIGITS || !text.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    if text.len() > 1 && text.starts_with('0') {
        return None;
    }
    text.parse().ok()
}

/// `START[,COUNT]`; an omitted count is 1.
fn range(text: &str) -> Option<(usize, usize)> {
    match text.split_once(',') {
        Some((start, count)) => Some((number(start)?, number(count)?)),
        None => Some((number(text)?, 1)),
    }
}

fn hunk_header(line: &str) -> Option<(usize, usize, usize, usize)> {
    let body = line.strip_prefix("@@ -")?.strip_suffix('\n')?;
    let (old, rest) = body.split_once(" +")?;
    let (new, rest) = rest.split_once(" @@")?;
    if !rest.is_empty() && !rest.starts_with(' ') {
        return None;
    }
    let (old_start, old_count) = range(old)?;
    let (new_start, new_count) = range(new)?;
    if old_start == 0 && old_count != 0 || new_start == 0 && new_count != 0 {
        return None;
    }
    Some((old_start, old_count, new_start, new_count))
}

/// The name of a `--- ` or `+++ ` line, without a tab-separated timestamp.
fn name<'a>(line: &'a str, prefix: &str) -> Option<&'a str> {
    let body = line.strip_prefix(prefix)?.strip_suffix('\n')?;
    let name = body.split_once('\t').map_or(body, |(n, _)| n);
    if name.is_empty() || name.ends_with(' ') || name.starts_with('"') {
        return None;
    }
    Some(name)
}

/// Strip exactly one leading component (owners' answer 54).
fn strip(name: &str) -> Option<&str> {
    let (first, rest) = name.split_once('/')?;
    (!first.is_empty() && valid_path(rest)).then_some(rest)
}

/// git's mode of a regular file: 100644 or 100755.
fn git_mode(text: &str) -> Result<u32, ErrorKind> {
    match text {
        "100644" => Ok(0o644),
        "100755" => Ok(0o755),
        t if t.len() == 6 && t.bytes().all(|b| (b'0'..=b'7').contains(&b)) => Err(ErrorKind::Unsupported),
        _ => Err(ErrorKind::GitHeader),
    }
}

fn hex(text: &str) -> bool {
    !text.is_empty() && text.len() <= 64 && text.bytes().all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase())
}

/// `index OLD..NEW[ MODE]`.
fn index_line(body: &str) -> Result<(), ErrorKind> {
    let (hashes, mode) = body.split_once(' ').map_or((body, None), |(h, m)| (h, Some(m)));
    let (old, new) = hashes.split_once("..").ok_or(ErrorKind::GitHeader)?;
    if !hex(old) || !hex(new) {
        return Err(ErrorKind::GitHeader);
    }
    mode.map_or(Ok(()), |m| git_mode(m).map(|_| ()))
}

/// Lines git writes for changes SPAM refuses (owners' answer 53).
const REFUSED: &[&str] = &[
    "old mode ",
    "new mode ",
    "similarity index ",
    "dissimilarity index ",
    "rename from ",
    "rename to ",
    "rename old ",
    "rename new ",
    "copy from ",
    "copy to ",
    "GIT binary patch",
    "Binary files ",
];

fn refused(line: &str) -> bool {
    REFUSED.iter().any(|p| line.starts_with(p))
}

/// What a `diff --git` section's extended headers said.
#[derive(Default)]
struct Git<'a> {
    line: &'a str,
    new_mode: Option<u32>,
    deleted: bool,
}

fn git_section<'a>(cur: &mut Cursor<'a>) -> Result<Git<'a>, Error> {
    let mut git = Git { line: cur.next().unwrap_or_default(), ..Git::default() };
    let mut index = false;
    loop {
        let Some(line) = cur.peek() else {
            return Err(cur.fail(ErrorKind::GitHeader));
        };
        if line.starts_with("--- ") {
            return Ok(git);
        }
        cur.next();
        let body = line.strip_suffix('\n').unwrap_or(line);
        if let Some(rest) = body.strip_prefix("index ") {
            if index {
                return Err(cur.back(ErrorKind::GitHeader));
            }
            index = true;
            index_line(rest).map_err(|k| cur.back(k))?;
        } else if let Some(mode) = body.strip_prefix("new file mode ") {
            if git.new_mode.is_some() {
                return Err(cur.back(ErrorKind::GitHeader));
            }
            git.new_mode = Some(git_mode(mode).map_err(|k| cur.back(k))?);
        } else if let Some(mode) = body.strip_prefix("deleted file mode ") {
            if git.deleted {
                return Err(cur.back(ErrorKind::GitHeader));
            }
            git_mode(mode).map_err(|k| cur.back(k))?;
            git.deleted = true;
        } else if refused(line) {
            return Err(cur.back(ErrorKind::Unsupported));
        } else {
            return Err(cur.back(ErrorKind::GitHeader));
        }
    }
}

/// The `---` and `+++` lines: the path and what happens to it.
fn file_header<'a>(cur: &mut Cursor<'a>) -> Result<(&'a str, &'a str, &'a str, Change), Error> {
    let old_line = cur.next().unwrap_or_default();
    let old = name(old_line, "--- ").ok_or_else(|| cur.back(ErrorKind::Header))?;
    let new_line = cur.next().ok_or_else(|| cur.fail(ErrorKind::Header))?;
    let new = name(new_line, "+++ ").ok_or_else(|| cur.back(ErrorKind::Header))?;
    let stripped = |n: &'a str| strip(n).ok_or_else(|| cur.back(ErrorKind::Path));
    let (path, change) = match (old == DEV_NULL, new == DEV_NULL) {
        (true, true) => return Err(cur.back(ErrorKind::DevNull)),
        (true, false) => (stripped(new)?, Change::Create(0o644)),
        (false, true) => (stripped(old)?, Change::Delete),
        (false, false) => {
            let path = stripped(new)?;
            if stripped(old)? != path {
                return Err(cur.back(ErrorKind::Rename));
            }
            (path, Change::Modify)
        }
    };
    Ok((old, new, path, change))
}

/// Which sides of the file have ended with a line that has no line feed.
#[derive(Default)]
struct Ended {
    old: bool,
    new: bool,
}

fn hunk<'a>(cur: &mut Cursor<'a>, ended: &mut Ended) -> Result<Hunk<'a>, Error> {
    let header = cur.next().unwrap_or_default();
    let at = cur.line - 1;
    let (old_start, old_count, new_start, new_count) =
        hunk_header(header).ok_or_else(|| cur.back(ErrorKind::HunkHeader))?;
    if old_count == 0 && new_count == 0 {
        return Err(cur.back(ErrorKind::HunkHeader));
    }
    let (mut old_left, mut new_left) = (old_count, new_count);
    let mut lines: Vec<Line<'a>> = Vec::new();
    // The previous line has already been marked as having no line feed.
    let mut marked = false;
    loop {
        let more = old_left > 0 || new_left > 0;
        let Some(line) = cur.peek() else {
            if more {
                return Err(cur.fail(ErrorKind::Hunk));
            }
            break;
        };
        if line.starts_with('\\') {
            cur.next();
            let last = match lines.last_mut() {
                Some(last) if line == NO_NEWLINE && !marked => last,
                _ => return Err(cur.back(ErrorKind::NoNewline)),
            };
            let (text, old, new) = match last {
                Line::Context(t) => (t, true, true),
                Line::Remove(t) => (t, true, false),
                Line::Add(t) => (t, false, true),
            };
            // Every line ends with a line feed (checked first); an empty line
            // without one would be no line at all.
            if text.len() < 2 {
                return Err(cur.back(ErrorKind::NoNewline));
            }
            *text = &text[..text.len() - 1];
            ended.old |= old;
            ended.new |= new;
            marked = true;
            continue;
        }
        if !more {
            break;
        }
        cur.next();
        // The first byte is ASCII in every accepted case, so `line[1..]` is a
        // character boundary there.
        let entry = match line.as_bytes()[0] {
            b' ' if old_left > 0 && new_left > 0 => {
                old_left -= 1;
                new_left -= 1;
                Line::Context(&line[1..])
            }
            b'-' if old_left > 0 => {
                old_left -= 1;
                Line::Remove(&line[1..])
            }
            b'+' if new_left > 0 => {
                new_left -= 1;
                Line::Add(&line[1..])
            }
            _ => return Err(cur.back(ErrorKind::Hunk)),
        };
        let (old, new) = match entry {
            Line::Context(_) => (true, true),
            Line::Remove(_) => (true, false),
            Line::Add(_) => (false, true),
        };
        if old && ended.old || new && ended.new {
            return Err(cur.back(ErrorKind::NoNewline));
        }
        lines.push(entry);
        marked = false;
    }
    Ok(Hunk { old_start, old_count, new_start, new_count, lines, line: at })
}

/// Hunks in order, not overlapping, at consistent line numbers; creations and
/// deletions shaped as such.
fn check_hunks(hunks: &[Hunk], change: Change) -> Result<(), Error> {
    let mut delta: isize = 0;
    let mut previous: Option<(usize, usize)> = None;
    for h in hunks {
        let fail = |kind| Error { kind, line: h.line };
        let position = h.old_position();
        if let Some((start, end)) = previous {
            if position <= start || position < end {
                return Err(fail(ErrorKind::Order));
            }
        }
        let expected = position.checked_add_signed(delta).ok_or(fail(ErrorKind::Order))?;
        if h.new_position() != expected {
            return Err(fail(ErrorKind::Order));
        }
        match change {
            Change::Create(_) if h.old_start != 0 || h.old_count != 0 || hunks.len() != 1 => {
                return Err(fail(ErrorKind::Change))
            }
            Change::Delete if h.new_count != 0 => return Err(fail(ErrorKind::Change)),
            _ => {}
        }
        // Counts are at most nine digits each: no overflow.
        delta += h.new_count as isize - h.old_count as isize;
        previous = Some((position, position + h.old_count));
    }
    Ok(())
}

/// Parse a whole patch. Every byte must belong to a file section.
pub fn parse(input: &[u8]) -> Result<Patch<'_>, Error> {
    let at = |kind, offset: usize| Error { kind, line: 1 + input[..offset].iter().filter(|&&b| b == b'\n').count() };
    if input.len() > MAX_PATCH {
        return Err(Error { kind: ErrorKind::Limit, line: 1 });
    }
    if let Some(n) = input.iter().position(|&b| b == 0) {
        return Err(at(ErrorKind::Binary, n));
    }
    let text = core::str::from_utf8(input).map_err(|e| at(ErrorKind::Encoding, e.valid_up_to()))?;
    if !text.is_empty() && !text.ends_with('\n') {
        return Err(at(ErrorKind::Unterminated, text.len()));
    }
    let mut offset = 0;
    for line in text.split_inclusive('\n') {
        if line.len() > MAX_LINE {
            return Err(at(ErrorKind::Limit, offset));
        }
        offset += line.len();
    }
    let mut cur = Cursor { rest: text, line: 1 };
    let mut files: Vec<FilePatch> = Vec::new();
    let mut paths = BTreeSet::new();
    let mut hunks_total = 0usize;
    while let Some(line) = cur.peek() {
        let git = if line.starts_with("diff --git ") {
            Some(git_section(&mut cur)?)
        } else if line.starts_with("--- ") {
            None
        } else if refused(line) {
            return Err(cur.fail(ErrorKind::Unsupported));
        } else {
            return Err(cur.fail(ErrorKind::Garbage));
        };
        let start = cur.line;
        let (old, new, path, mut change) = file_header(&mut cur)?;
        if let Some(git) = git {
            let fail = Error { kind: ErrorKind::GitHeader, line: start };
            let expected_old = if old == DEV_NULL { None } else { Some(old) };
            let expected_new = if new == DEV_NULL { None } else { Some(new) };
            let a = old.strip_prefix("a/");
            let b = new.strip_prefix("b/");
            let names_ok = expected_old.is_none_or(|_| a == Some(path)) && expected_new.is_none_or(|_| b == Some(path));
            let line_ok = git.line == format!("diff --git a/{} b/{}\n", path, path);
            match (change, git.new_mode, git.deleted) {
                (Change::Create(_), Some(mode), false) => change = Change::Create(mode),
                (Change::Delete, None, true) | (Change::Modify, None, false) => {}
                _ => return Err(fail),
            }
            if !names_ok || !line_ok {
                return Err(fail);
            }
        }
        if files.len() >= MAX_FILES {
            return Err(Error { kind: ErrorKind::Limit, line: start });
        }
        if !paths.insert(path) {
            return Err(Error { kind: ErrorKind::Duplicate, line: start });
        }
        let mut hunks = Vec::new();
        let mut ended = Ended::default();
        while let Some(line) = cur.peek() {
            if !line.starts_with("@@ ") {
                break;
            }
            hunks_total += 1;
            if hunks_total > MAX_HUNKS {
                return Err(cur.fail(ErrorKind::Limit));
            }
            hunks.push(hunk(&mut cur, &mut ended)?);
        }
        if hunks.is_empty() {
            return Err(Error { kind: ErrorKind::NoHunks, line: start });
        }
        check_hunks(&hunks, change)?;
        files.push(FilePatch { path, change, hunks });
    }
    if files.is_empty() {
        return Err(Error { kind: ErrorKind::Empty, line: 1 });
    }
    Ok(Patch { files })
}
