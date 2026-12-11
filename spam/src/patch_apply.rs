//! Apply a parsed patch (`patch.rs`) to a directory tree (D-129), all or nothing.
//!
//! Every file is read and every result computed in memory first; nothing is
//! written unless every hunk of every file matches exactly. Then everything is
//! staged: each new content is written to a new temporary file beside its target,
//! and each file to delete is moved aside to a new temporary name in its
//! directory, so a directory that forbids the change is found here. Only when all
//! are staged are the new contents renamed over their targets and the moved files
//! unlinked. A refused patch leaves every file's content, permissions and
//! modification time as they were (reading a target may update its access time);
//! a failure while staging removes the temporary files and moves the set-aside
//! files back (the directories touched get a new modification time). A failure in
//! the final step can leave some files changed: an I/O error, or a target the
//! caller's own tree does not let this user replace although its directory is
//! writable (in a sticky directory, immutable, a mount point), which a tree
//! unpacked by `tar` cannot contain. The caller discards the tree on any error.
//! Paths are opened one component at a time without following symbolic links.
//! Directories are never created or removed.
use crate::fs::{self, Fd};
use crate::package;
use crate::patch::{self, Change, FilePatch, Line};
use alloc::collections::BTreeSet;
use alloc::ffi::CString;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use sloplibc::{ffi, io::write_all};

/// The largest file a patch may change or delete, and the largest result.
pub const MAX_TARGET: usize = 64 * 1024 * 1024;
/// All new contents of one patch together (D-096's unpacked limit).
pub const MAX_RESULT: usize = package::MAX_UNPACKED;
const TEMPORARY: &str = ".spam-patch-";

/// Why one file of the tree does not take its part of the patch.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Problem {
    /// The file (or a directory above it) does not exist.
    Missing,
    /// A file to be created already exists (in any form).
    Exists,
    /// A directory on the way is a symbolic link or not a directory.
    NotDirectory,
    /// Not a regular file (a symbolic link, directory, device, FIFO, socket).
    NotRegular,
    /// A regular file with more than one hard link.
    Linked,
    /// Larger than `MAX_TARGET` (before or after the change).
    TooLarge,
    /// Contains a NUL byte: not a text file.
    Binary,
    /// Not UTF-8: not a text file.
    Encoding,
    /// The 1-based hunk whose context or removed lines are not exactly at its
    /// stated line numbers, or that runs past the end of the file.
    Mismatch(usize),
    /// A deletion that does not remove the whole content.
    NotEmpty,
    /// A filesystem error reading the file (errno).
    Io(i32),
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    /// The patch text is refused.
    Patch(patch::Error),
    /// A file of the tree does not match; nothing was changed.
    File { path: String, problem: Problem },
    /// The new contents together exceed `MAX_RESULT`; nothing was changed.
    Limit,
    /// The time does not fit a timestamp; nothing was changed.
    Time,
    /// A filesystem error while writing (errno); see the module comment.
    Io(i32),
}

/// Apply one file's hunks to its old content (empty for a creation). Pure.
pub fn apply_file(old: &str, file: &FilePatch) -> Result<String, Problem> {
    let mut lines = old.split_inclusive('\n');
    let mut out = String::new();
    let mut consumed = 0usize;
    let push = |out: &mut String, text: &str, hunk: usize| {
        // Only the last line of a file may lack its line feed.
        if !out.is_empty() && !out.ends_with('\n') {
            return Err(Problem::Mismatch(hunk));
        }
        if text.len() > MAX_TARGET - out.len() {
            return Err(Problem::TooLarge);
        }
        out.push_str(text);
        Ok(())
    };
    for (n, h) in file.hunks.iter().enumerate() {
        let number = n + 1;
        while consumed < h.old_position() {
            let line = lines.next().ok_or(Problem::Mismatch(number))?;
            push(&mut out, line, number)?;
            consumed += 1;
        }
        for line in &h.lines {
            match *line {
                Line::Context(text) | Line::Remove(text) => {
                    if lines.next() != Some(text) {
                        return Err(Problem::Mismatch(number));
                    }
                    consumed += 1;
                    if let Line::Context(_) = line {
                        push(&mut out, text, number)?;
                    }
                }
                Line::Add(text) => push(&mut out, text, number)?,
            }
        }
    }
    let last = file.hunks.len();
    for line in lines {
        push(&mut out, line, last)?;
    }
    if file.change == Change::Delete && !out.is_empty() {
        return Err(Problem::NotEmpty);
    }
    Ok(out)
}

fn io(e: fs::Error) -> Problem {
    match e {
        fs::Error::Io(ffi::ENOENT) => Problem::Missing,
        // ELOOP: a symbolic link opened with O_NOFOLLOW.
        fs::Error::Io(40) | fs::Error::Io(ffi::ENOTDIR) => Problem::NotDirectory,
        fs::Error::Io(n) => Problem::Io(n),
        _ => Problem::Io(ffi::EIO),
    }
}

/// A private copy of the caller's tree descriptor.
fn root(tree: i32) -> Result<Fd, fs::Error> {
    let dot = fs::cstr(".")?;
    // SAFETY: dot is terminated; tree is the caller's open directory.
    fs::cvt(unsafe { ffi::openat(tree, dot.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC) }).map(Fd)
}

/// A directory below the tree ("" is the tree), walked without following links.
fn directory(tree: i32, dirs: &str) -> Result<Fd, Problem> {
    let mut fd = root(tree).map_err(io)?;
    for component in dirs.split('/').filter(|c| !c.is_empty()) {
        fd = fd.dir(component).map_err(io)?;
    }
    Ok(fd)
}

fn split(path: &str) -> (&str, &str) {
    path.rsplit_once('/').unwrap_or(("", path))
}

/// The directory holding `path`, and its last component.
fn parent(tree: i32, path: &str) -> Result<(Fd, &str), Problem> {
    let (dirs, leaf) = split(path);
    Ok((directory(tree, dirs)?, leaf))
}

/// Read a bounded single-link regular text file; returns it and its permission bits.
fn read_text(dir: &Fd, leaf: &str) -> Result<(String, u32), Problem> {
    let fd = dir.open(leaf, 0).map_err(|e| match io(e) {
        Problem::NotDirectory => Problem::NotRegular,
        p => p,
    })?;
    let st = fd.stat().map_err(io)?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG {
        return Err(Problem::NotRegular);
    }
    if st.st_nlink != 1 {
        return Err(Problem::Linked);
    }
    if st.st_size < 0 || st.st_size as u64 > MAX_TARGET as u64 {
        return Err(Problem::TooLarge);
    }
    let mut data = Vec::new();
    let mut buffer = [0u8; 8192];
    loop {
        // SAFETY: buffer is writable for exactly its length.
        let n = unsafe { ffi::read(fd.0, buffer.as_mut_ptr().cast(), buffer.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return Err(Problem::Io(ffi::errno()));
        }
        if n == 0 {
            break;
        }
        if n as usize > MAX_TARGET - data.len() {
            return Err(Problem::TooLarge);
        }
        data.extend_from_slice(&buffer[..n as usize]);
    }
    fd.close().map_err(io)?;
    if data.contains(&0) {
        return Err(Problem::Binary);
    }
    let text = String::from_utf8(data).map_err(|_| Problem::Encoding)?;
    Ok((text, st.st_mode & 0o777))
}

/// One file's computed change.
struct Planned<'a> {
    path: &'a str,
    /// The new content and permission bits; None for a deletion.
    content: Option<(String, u32)>,
}

fn plan<'a>(tree: i32, file: &FilePatch<'a>) -> Result<Planned<'a>, Problem> {
    let (dir, leaf) = parent(tree, file.path)?;
    let (old, mode) = match file.change {
        Change::Create(mode) => match fs::lstat(&dir, leaf) {
            Ok(_) => return Err(Problem::Exists),
            Err(fs::Error::Io(ffi::ENOENT)) => (String::new(), mode),
            Err(e) => return Err(io(e)),
        },
        Change::Modify | Change::Delete => read_text(&dir, leaf)?,
    };
    dir.close().map_err(io)?;
    let new = apply_file(&old, file)?;
    let content = (file.change != Change::Delete).then_some((new, mode));
    Ok(Planned { path: file.path, content })
}

fn timespec(time: u64) -> Result<[ffi::Timespec; 2], Error> {
    let t = ffi::Timespec { tv_sec: i64::try_from(time).map_err(|_| Error::Time)?, tv_nsec: 0 };
    Ok([t, t])
}

fn stamp(fd: &Fd, time: &[ffi::Timespec; 2]) -> Result<(), fs::Error> {
    // SAFETY: fd is open; a null path sets the descriptor's own times.
    fs::cvt(unsafe { ffi::utimensat(fd.0, core::ptr::null(), time.as_ptr(), 0) }).map(|_| ())
}

/// Write `content` to a new temporary file in `dir`; returns its name.
fn stage(dir: &Fd, content: &str, mode: u32, time: &[ffi::Timespec; 2]) -> Result<String, fs::Error> {
    let name = fs::random_name(TEMPORARY)?;
    let c = CString::new(name.as_str()).map_err(|_| fs::Error::Invalid("NUL in name"))?;
    // SAFETY: one terminated component; exclusive creation never follows or replaces.
    let fd = Fd(fs::cvt(unsafe {
        ffi::openat(
            dir.0,
            c.as_ptr(),
            ffi::O_WRONLY | ffi::O_CREAT | ffi::O_EXCL | ffi::O_NOFOLLOW | ffi::O_CLOEXEC,
            0o600u32,
        )
    })?);
    let written = (|| {
        write_all(fd.0, content.as_bytes()).map_err(|e| fs::Error::Io(e.0))?;
        fd.mode(mode)?;
        stamp(&fd, time)?;
        fd.sync()?;
        fd.close()
    })();
    match written {
        Ok(()) => Ok(name),
        Err(e) => {
            let _removed = dir.unlink(&name);
            Err(e)
        }
    }
}

/// Move the file `leaf` aside to a new temporary name in `dir`: an empty file is
/// created exclusively under that name and then replaced, so nothing else is ever
/// overwritten. Returns the name.
fn set_aside(dir: &Fd, leaf: &str) -> Result<String, fs::Error> {
    let name = fs::random_name(TEMPORARY)?;
    let c = CString::new(name.as_str()).map_err(|_| fs::Error::Invalid("NUL in name"))?;
    // SAFETY: one terminated component; exclusive creation never follows or replaces.
    let fd = Fd(fs::cvt(unsafe {
        ffi::openat(
            dir.0,
            c.as_ptr(),
            ffi::O_WRONLY | ffi::O_CREAT | ffi::O_EXCL | ffi::O_NOFOLLOW | ffi::O_CLOEXEC,
            0o600u32,
        )
    })?);
    match fd.close().and_then(|()| dir.rename(leaf, dir, &name)) {
        Ok(()) => Ok(name),
        Err(e) => {
            let _removed = dir.unlink(&name);
            Err(e)
        }
    }
}

/// One staged file: a temporary file with its new content, or the temporary
/// name a file to delete was moved to.
enum Staged {
    Content(String),
    Moved(String),
}

/// Undo staging: remove the temporary files and move set-aside files back.
fn unstage(tree: i32, staged: &[(&str, Staged)]) {
    for (path, s) in staged {
        if let Ok((dir, leaf)) = parent(tree, path) {
            let _undone = match s {
                Staged::Content(name) => dir.unlink(name),
                Staged::Moved(name) => dir.rename(name, &dir, leaf),
            };
        }
    }
}

fn os(e: fs::Error) -> Error {
    match e {
        fs::Error::Io(n) => Error::Io(n),
        _ => Error::Io(ffi::EIO),
    }
}

/// Parse `input` and apply it below the directory `tree` (borrowed). Changed and
/// created files, and the directories that hold them, get `time` (seconds since
/// the epoch) as access and modification time.
pub fn apply(tree: i32, input: &[u8], time: u64) -> Result<(), Error> {
    let parsed = patch::parse(input).map_err(Error::Patch)?;
    let time = timespec(time)?;
    let mut planned = Vec::new();
    let mut total = 0usize;
    for file in &parsed.files {
        let p = plan(tree, file).map_err(|problem| Error::File { path: file.path.to_string(), problem })?;
        if let Some((content, _)) = &p.content {
            total = total.checked_add(content.len()).ok_or(Error::Limit)?;
            if total > MAX_RESULT {
                return Err(Error::Limit);
            }
        }
        planned.push(p);
    }
    // Stage every change beside its target before replacing anything.
    let mut staged: Vec<(&str, Staged)> = Vec::new();
    for p in &planned {
        let result = parent(tree, p.path)
            .map_err(|_| fs::Error::Io(ffi::ENOENT))
            .and_then(|(dir, leaf)| match &p.content {
                Some((content, mode)) => stage(&dir, content, *mode, &time).map(Staged::Content),
                None => set_aside(&dir, leaf).map(Staged::Moved),
            });
        match result {
            Ok(s) => staged.push((p.path, s)),
            Err(e) => {
                unstage(tree, &staged);
                return Err(os(e));
            }
        }
    }
    let mut directories = BTreeSet::new();
    for (path, s) in &staged {
        let (dir, leaf) = parent(tree, path).map_err(|_| Error::Io(ffi::ENOENT))?;
        match s {
            Staged::Content(name) => dir.rename(name, &dir, leaf).map_err(os)?,
            Staged::Moved(name) => dir.unlink(name).map_err(os)?,
        }
        directories.insert(split(path).0);
    }
    for d in directories {
        let dir = directory(tree, d).map_err(|_| Error::Io(ffi::ENOENT))?;
        stamp(&dir, &time).map_err(os)?;
        dir.sync().map_err(os)?;
    }
    Ok(())
}
