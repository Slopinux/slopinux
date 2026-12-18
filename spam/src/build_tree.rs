//! Trees a build leaves behind (Stage 8 #11 part 3, D-133). A build script wrote
//! them, so they are hostile data (D-112, "The build area after a run"): nothing
//! here follows a symbolic link, executes anything or trusts a mode or a size.
//!
//! `collect` turns `$DESTDIR` (or `spam package`'s `payload/`) into package
//! entries, refusing what a package may not hold; `remove` deletes a whole build
//! area, whatever the script made of it.
use crate::fs::{self, cstr, Error, Fd, Result};
use crate::package::{self, Content, Entry};
use alloc::ffi::CString;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use sloplibc::ffi;

const AT_REMOVEDIR: i32 = 0x200;
const ENOTEMPTY: i32 = 39;
const EACCES: i32 = 13;
/// Names read from a directory before acting on them (`remove`).
const BATCH: usize = 1024;

/// Why `collect` refuses a tree: the path below the tree's root ("." for the
/// root) and the problem.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Refusal {
    pub path: String,
    pub problem: &'static str,
}

fn refuse(path: &str, problem: &'static str) -> Refusal {
    Refusal { path: if path.is_empty() { ".".to_string() } else { path.to_string() }, problem }
}

fn io(path: &str, e: Error) -> Refusal {
    refuse(
        path,
        match e {
            Error::Io(2) => "does not exist",
            Error::Io(EACCES) => "cannot be read (permission denied)",
            Error::Io(40) => "changed into a symbolic link while it was read",
            Error::Io(_) => "cannot be read",
            _ => "is not a readable entry",
        },
    )
}

fn stat_at(dir: &Fd, name: &str) -> Result<ffi::Stat> {
    fs::lstat(dir, name)
}

struct Walk {
    entries: Vec<Entry>,
    bytes: usize,
    uid: u32,
}

impl Walk {
    fn directory(&mut self, dir: &Fd, prefix: &str, depth: usize) -> core::result::Result<(), Refusal> {
        let shown = if prefix.is_empty() { "." } else { prefix };
        let names = dir.children(shown).map_err(|e| match e {
            Error::Invalid("non-UTF8 state entry") => refuse(prefix, "holds a name that is not UTF-8"),
            Error::Invalid(_) => refuse(prefix, "holds an invalid name"),
            Error::TooManyEntries(_) => refuse(
                prefix,
                "holds more than 32,768 entries, the most spam reads from one directory",
            ),
            e => io(prefix, e),
        })?;
        for name in names {
            let path = if prefix.is_empty() { name.clone() } else { format!("{}/{}", prefix, name) };
            if !package::valid_path(&path) || depth >= 128 {
                return Err(refuse(&path, "is not a valid package path (control characters, over 255 bytes per name, 4,095 in all, or 128 levels)"));
            }
            if self.entries.len() >= package::MAX_ENTRIES {
                return Err(refuse(&path, "is beyond the 4,096 entries a package may hold"));
            }
            let st = stat_at(dir, &name).map_err(|e| io(&path, e))?;
            if st.st_uid != self.uid {
                return Err(refuse(&path, "is not owned by the user who builds"));
            }
            let mode = st.st_mode & 0o7777;
            let kind = st.st_mode & ffi::S_IFMT;
            if kind != ffi::S_IFLNK && mode & 0o7000 != 0 {
                return Err(refuse(&path, "has a set-user-ID, set-group-ID or sticky bit"));
            }
            match kind {
                ffi::S_IFDIR => {
                    self.entries.push(Entry { path: path.clone(), mode, content: Content::Directory });
                    let sub = dir.dir(&name).map_err(|e| io(&path, e))?;
                    let again = sub.stat().map_err(|e| io(&path, e))?;
                    if again.st_dev != st.st_dev || again.st_ino != st.st_ino {
                        return Err(refuse(&path, "changed while it was read"));
                    }
                    self.directory(&sub, &path, depth + 1)?;
                }
                ffi::S_IFREG => {
                    if st.st_nlink != 1 {
                        return Err(refuse(&path, "is a hard link (a package holds no hard links)"));
                    }
                    let size = usize::try_from(st.st_size).map_err(|_| refuse(&path, "has an invalid size"))?;
                    if size > package::MAX_UNPACKED - self.bytes {
                        return Err(refuse(&path, "goes beyond the 256 MiB a package may unpack to"));
                    }
                    let data = dir.read(&name, size, false).map_err(|e| match e {
                        Error::Invalid(_) => refuse(&path, "changed while it was read"),
                        e => io(&path, e),
                    })?;
                    if data.len() != size {
                        return Err(refuse(&path, "changed while it was read"));
                    }
                    self.bytes += size;
                    self.entries.push(Entry { path, mode, content: Content::File(data) });
                }
                ffi::S_IFLNK => {
                    let target = dir.readlink(&name).map_err(|_| refuse(&path, "is a symbolic link with an unreadable, non-UTF-8 or over-long target"))?;
                    if target.len() > package::MAX_UNPACKED - self.bytes {
                        return Err(refuse(&path, "goes beyond the 256 MiB a package may unpack to"));
                    }
                    self.bytes += target.len();
                    self.entries.push(Entry { path, mode: 0o777, content: Content::Symlink(target) });
                }
                _ => return Err(refuse(&path, "is a device, FIFO or socket (a package holds files, directories and symbolic links)")),
            }
        }
        Ok(())
    }
}

/// The entries of the directory `name` below `parent`, which become a package's
/// files: every regular file, directory and symbolic link, with its permission
/// bits, paths relative to `name`. Refused: anything not owned by this user,
/// set-ID and sticky bits, hard links, devices, FIFOs and sockets, names that are
/// not valid package paths, more than D-096's 4,096 entries or 256 MiB, and an
/// empty tree. Link targets are checked by the package writer (D-096: relative,
/// inside the tree).
pub fn collect(parent: &Fd, name: &str) -> core::result::Result<Vec<Entry>, Refusal> {
    let root = parent.dir(name).map_err(|e| match e {
        Error::Io(40 | 20) => refuse("", "is a symbolic link or not a directory"),
        e => io("", e),
    })?;
    let st = root.stat().map_err(|e| io("", e))?;
    let uid = fs::uid();
    if st.st_uid != uid {
        return Err(refuse("", "is not owned by the user who builds"));
    }
    let mut walk = Walk { entries: Vec::new(), bytes: 0, uid };
    walk.directory(&root, "", 0)?;
    if walk.entries.is_empty() {
        return Err(refuse("", "is empty: nothing was installed into it"));
    }
    Ok(walk.entries)
}

/// One raw directory name (any bytes but NUL and '/').
fn raw_names(dir: &Fd, limit: usize) -> Result<Vec<CString>> {
    let copy = dir.dir(".")?;
    // SAFETY: copy owns a readable directory descriptor; fdopendir takes it over.
    let stream = unsafe { ffi::fdopendir(copy.0) };
    if stream.is_null() {
        return Err(Error::Io(ffi::errno()));
    }
    core::mem::forget(copy);
    let mut names = Vec::new();
    let result = loop {
        if names.len() >= limit {
            break Ok(());
        }
        // SAFETY: startup initialized this thread's errno slot (D-155); SPAM has
        // no signal handlers or other threads.
        unsafe { ffi::set_errno(0) };
        // SAFETY: stream stays open until closedir below.
        let p = unsafe { ffi::readdir(stream) };
        if p.is_null() {
            break if ffi::errno() == 0 { Ok(()) } else { Err(Error::Io(ffi::errno())) };
        }
        // SAFETY: as in `Fd::children`: the record length bounds the name.
        let reclen = unsafe { core::ptr::addr_of!((*p).d_reclen).read() } as usize;
        if reclen < 20 {
            break Err(Error::Invalid("short directory entry"));
        }
        // SAFETY: readdir checked d_reclen within its buffer.
        let raw = unsafe { core::slice::from_raw_parts(core::ptr::addr_of!((*p).d_name).cast::<u8>(), (reclen - 19).min(256)) };
        let Some(end) = raw.iter().position(|&b| b == 0) else {
            break Err(Error::Invalid("unterminated directory entry"));
        };
        let name = &raw[..end];
        if name == b"." || name == b".." {
            continue;
        }
        match CString::new(name) {
            Ok(n) => names.push(n),
            Err(_) => break Err(Error::Invalid("directory entry with NUL")),
        }
    };
    // SAFETY: the stream is closed once.
    let closed = fs::cvt(unsafe { ffi::closedir(stream) });
    result.and(closed).map(|_| names)
}

/// Give this user read, write and search permission on the directory `name`
/// below `dir` (the script may have taken them away), without following a link.
fn open_up(dir: &Fd, name: &core::ffi::CStr) -> Result<()> {
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st has the C ABI layout; name is terminated.
    fs::cvt(unsafe { ffi::fstatat(dir.0, name.as_ptr(), st.as_mut_ptr(), ffi::AT_SYMLINK_NOFOLLOW) })?;
    // SAFETY: fstatat succeeded.
    let st = unsafe { st.assume_init() };
    if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_mode & 0o700 == 0o700 {
        return Ok(());
    }
    // SAFETY: an O_PATH descriptor of the directory itself, never following a link.
    let fd = Fd(fs::cvt(unsafe {
        ffi::openat(dir.0, name.as_ptr(), ffi::O_PATH | ffi::O_NOFOLLOW | ffi::O_DIRECTORY | ffi::O_CLOEXEC)
    })?);
    // fchmod refuses O_PATH descriptors; the /proc link names exactly this one.
    let path = cstr(&format!("/proc/self/fd/{}", fd.0))?;
    // SAFETY: path is terminated; it resolves to the directory opened above.
    fs::cvt(unsafe { ffi::chmod(path.as_ptr(), 0o700) })?;
    Ok(())
}

/// Remove the directory `name` below `parent` and everything in it. Nothing is
/// followed; directories the script made unreadable are opened up first. Works
/// one directory at a time, holding one descriptor, so neither the tree's depth
/// nor the number of names in a directory is bounded by memory or descriptors.
/// The build must have ended: no process may still change the tree.
pub fn remove(parent: &Fd, name: &str) -> Result<()> {
    let top = cstr(name)?;
    open_up(parent, &top)?;
    let mut current = parent.dir(name)?;
    let mut depth = 0usize;
    loop {
        let names = raw_names(&current, BATCH)?;
        if names.is_empty() {
            if depth == 0 {
                drop(current);
                // SAFETY: top is terminated; removes only the now empty directory.
                fs::cvt(unsafe { ffi::unlinkat(parent.0, top.as_ptr(), AT_REMOVEDIR) })?;
                return parent.sync();
            }
            // The emptied directory is removed when its parent is listed again.
            current = current.dir("..")?;
            depth -= 1;
            continue;
        }
        for n in names {
            let mut st = core::mem::MaybeUninit::zeroed();
            // SAFETY: as in `open_up`.
            fs::cvt(unsafe { ffi::fstatat(current.0, n.as_ptr(), st.as_mut_ptr(), ffi::AT_SYMLINK_NOFOLLOW) })?;
            // SAFETY: fstatat succeeded.
            let st: ffi::Stat = unsafe { st.assume_init() };
            if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR {
                // SAFETY: n is terminated; unlinks one non-directory entry.
                fs::cvt(unsafe { ffi::unlinkat(current.0, n.as_ptr(), 0) })?;
                continue;
            }
            // SAFETY: n is terminated; removes the directory only if it is empty.
            if unsafe { ffi::unlinkat(current.0, n.as_ptr(), AT_REMOVEDIR) } == 0 {
                continue;
            }
            let e = ffi::errno();
            if e != ENOTEMPTY && e != ffi::EEXIST {
                return Err(Error::Io(e));
            }
            open_up(&current, &n)?;
            let text = n.to_str().map_err(|_| Error::Invalid("non-UTF8 build entry"));
            current = match text {
                Ok(t) => current.dir(t)?,
                Err(_) => {
                    // SAFETY: n is terminated; a directory, opened without following.
                    Fd(fs::cvt(unsafe {
                        ffi::openat(current.0, n.as_ptr(), ffi::O_DIRECTORY | ffi::O_NOFOLLOW | ffi::O_CLOEXEC | ffi::O_NONBLOCK)
                    })?)
                }
            };
            depth += 1;
            break;
        }
    }
}
