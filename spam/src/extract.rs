//! Extract verified packages into a NEW private directory, never over an existing
//! tree. Walk each parent through openat(O_DIRECTORY|O_NOFOLLOW); create files
//! exclusively. No package-provided path is passed as a multi-component syscall
//! path. The caller must own/control the parent directory and keep it private
//! against concurrent changes by the same uid. I/O failure may leave an unpublished
//! staging directory; profile publication/recovery belongs to Stage 8 #5.
//! Source archives (D-129) use the same code through `extract_nodes`, with a fixed
//! modification time for every entry so that builds are reproducible.
use crate::package::{valid_path, Content, VerifiedPackage};
use alloc::{ffi::CString, vec::Vec};
use sloplibc::{ffi, io::write_all};

/// What one entry is, borrowed: a package's verified entries and a source
/// archive's validated entries are extracted by the same code.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Item<'a> {
    File(&'a [u8]),
    Directory,
    Symlink(&'a str),
}
/// One entry to create. The list must already be validated as D-096 requires
/// (`package::validate_views`): sorted, unique, explicit directory parents.
pub(crate) struct Node<'a> {
    pub path: &'a str,
    pub mode: u32,
    pub item: Item<'a>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    Destination,
    Io(i32),
}
fn check(n: i32) -> Result<i32, Error> {
    if n < 0 {
        Err(Error::Io(ffi::errno()))
    } else {
        Ok(n)
    }
}
fn name(s: &str) -> Result<CString, Error> {
    CString::new(s).map_err(|_| Error::Destination)
}
fn close(fd: i32) -> Result<(), Error> {
    // SAFETY: fd is an owned descriptor; close is called exactly once.
    check(unsafe { ffi::close(fd) }).map(|_| ())
}
fn open_dir(parent: i32, component: &str) -> Result<i32, Error> {
    let c = name(component)?;
    // SAFETY: c is terminated; parent is borrowed, flags require a real directory.
    check(unsafe {
        ffi::openat(
            parent,
            c.as_ptr(),
            ffi::O_DIRECTORY | ffi::O_NOFOLLOW | ffi::O_CLOEXEC,
        )
    })
}
fn walk(root: i32, path: &str) -> Result<i32, Error> {
    let mut fd = open_dir(root, ".")?;
    if path.is_empty() {
        return Ok(fd);
    }
    for component in path.split('/') {
        let next = open_dir(fd, component);
        let closed = close(fd);
        match (next, closed) {
            (Ok(n), Ok(())) => fd = n,
            (Ok(n), Err(e)) => {
                let _closed = close(n);
                return Err(e);
            }
            (Err(e), _) => return Err(e),
        }
    }
    Ok(fd)
}
fn with_parent(
    root: i32,
    path: &str,
    action: impl FnOnce(i32, &CString) -> Result<(), Error>,
) -> Result<(), Error> {
    let (parent, leaf) = path.rsplit_once('/').unwrap_or(("", path));
    let c = name(leaf)?;
    let fd = walk(root, parent)?;
    let result = action(fd, &c);
    let closed = close(fd);
    result.and(closed)
}
/// Set both times of an open object (`path` None) or of one entry that is never
/// followed (a symbolic link).
fn stamp(fd: i32, path: Option<&CString>, time: &[ffi::Timespec; 2]) -> Result<(), Error> {
    let (path, flags) = match path {
        Some(p) => (p.as_ptr(), ffi::AT_SYMLINK_NOFOLLOW),
        None => (core::ptr::null(), 0),
    };
    // SAFETY: time points to two timespecs; path is null (the descriptor itself) or
    // one terminated component that is not followed.
    check(unsafe { ffi::utimensat(fd, path, time.as_ptr(), flags) }).map(|_| ())
}
fn populate(entries: &[Node], root: i32, time: Option<&[ffi::Timespec; 2]>) -> Result<(), Error> {
    for e in entries {
        with_parent(root, e.path, |parent, leaf| {
            match e.item {
                Item::Directory => {
                    // SAFETY: parent is an open directory; leaf is one terminated component.
                    check(unsafe { ffi::mkdirat(parent, leaf.as_ptr(), 0o700) })?;
                }
                Item::File(data) => {
                    // SAFETY: one component, create-only, never follow or replace a link.
                    let fd = check(unsafe {
                        ffi::openat(
                            parent,
                            leaf.as_ptr(),
                            ffi::O_WRONLY
                                | ffi::O_CREAT
                                | ffi::O_EXCL
                                | ffi::O_NOFOLLOW
                                | ffi::O_CLOEXEC,
                            0o600u32,
                        )
                    })?;
                    let result = (|| {
                        write_all(fd, data).map_err(|e| Error::Io(e.0))?;
                        // SAFETY: fd is an owned regular file, mode has been validated.
                        check(unsafe { ffi::fchmod(fd, e.mode) })?;
                        if let Some(time) = time {
                            stamp(fd, None, time)?;
                        }
                        // SAFETY: fd is an open regular file.
                        check(unsafe { ffi::fsync(fd) })?;
                        Ok(())
                    })();
                    let closed = close(fd);
                    result.and(closed)?;
                }
                Item::Symlink(_) => {} // Created only after all regular files.
            }
            Ok(())
        })?;
    }
    for e in entries {
        if let Item::Symlink(target) = e.item {
            let target = name(target)?;
            with_parent(root, e.path, |parent, leaf| {
                // SAFETY: strings are terminated; target is verified to remain in root.
                check(unsafe { ffi::symlinkat(target.as_ptr(), parent, leaf.as_ptr()) })?;
                match time {
                    Some(time) => stamp(parent, Some(leaf), time),
                    None => Ok(()),
                }
            })?;
        }
    }
    // Children before parents: a read-only or unsearchable final directory mode
    // must not prevent constructing its contents. Links are never opened here.
    // A directory's time is set last, after every change inside it.
    for e in entries.iter().rev() {
        if matches!(e.item, Item::Directory) {
            let fd = walk(root, e.path)?;
            // SAFETY: fd is a directory reached without following a symlink.
            let result = check(unsafe { ffi::fchmod(fd, e.mode) }).and_then(|_| match time {
                Some(time) => stamp(fd, None, time),
                None => Ok(()),
            });
            // SAFETY: fd is still open.
            let synced = check(unsafe { ffi::fsync(fd) });
            let closed = close(fd);
            result.and(synced).map(|_| ()).and(closed)?;
        }
    }
    if let Some(time) = time {
        stamp(root, None, time)?;
    }
    // SAFETY: root is the newly created directory descriptor.
    check(unsafe { ffi::fsync(root) }).map(|_| ())
}
/// Create `leaf` (a single name that does not exist) below `parent` and the
/// validated `nodes` in it. With `time` (seconds since the epoch), every entry
/// and the new root get that access and modification time.
pub(crate) fn extract_nodes(nodes: &[Node], parent: i32, leaf: &str, time: Option<u64>) -> Result<(), Error> {
    if !valid_path(leaf) || leaf.contains('/') {
        return Err(Error::Destination);
    }
    let time = match time {
        Some(t) => {
            let t = ffi::Timespec { tv_sec: i64::try_from(t).map_err(|_| Error::Destination)?, tv_nsec: 0 };
            Some([t, t])
        }
        None => None,
    };
    let c = name(leaf)?;
    // SAFETY: one validated component beneath the caller's directory descriptor.
    check(unsafe { ffi::mkdirat(parent, c.as_ptr(), 0o700) })?;
    let root = open_dir(parent, leaf)?;
    // SAFETY: root is owned; clear inherited setgid/default-ACL mode effects.
    let secured = check(unsafe { ffi::fchmod(root, 0o700) });
    let result = secured.and_then(|_| populate(nodes, root, time.as_ref()));
    let closed = close(root);
    result.and(closed)?;
    // SAFETY: parent is borrowed and valid for this call.
    check(unsafe { ffi::fsync(parent) }).map(|_| ())
}
impl VerifiedPackage {
    /// `leaf` must be a single name that does not exist. Parent is borrowed; the
    /// package root stays private (0700). No ownership, set-ID bits or xattrs are
    /// restored. Failure never overwrites an existing destination.
    pub fn extract_at(&self, parent: i32, leaf: &str) -> Result<(), Error> {
        let nodes: Vec<Node> = self
            .entries()
            .iter()
            .map(|e| Node {
                path: &e.path,
                mode: e.mode,
                item: match &e.content {
                    Content::File(data) => Item::File(data),
                    Content::Directory => Item::Directory,
                    Content::Symlink(target) => Item::Symlink(target),
                },
            })
            .collect();
        extract_nodes(&nodes, parent, leaf, None)
    }
}
