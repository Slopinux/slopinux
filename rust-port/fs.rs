//! Filesystem operations for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

use crate::ffi::{CString, OsString, c_char, c_int, c_void};
use crate::fmt;
use crate::fs::TryLockError;
use crate::io::{self, BorrowedCursor, IoSlice, IoSliceMut, SeekFrom};
use crate::path::{Path, PathBuf};
use crate::sys::time::SystemTime;
use core::mem::size_of;

pub use crate::sys::fs::common::Dir;

const SEEK_SET: c_int = 0;
const SEEK_CUR: c_int = 1;
const SEEK_END: c_int = 2;
const LOCK_SH: c_int = 1;
const LOCK_EX: c_int = 2;
const LOCK_NB: c_int = 4;
const LOCK_UN: c_int = 8;
const UTIME_OMIT: i64 = (1_i64 << 30) - 2;

#[repr(C)]
#[derive(Copy, Clone)]
struct StdStat {
    dev: u64,
    ino: u64,
    nlink: u64,
    rdev: u64,
    size: u64,
    blocks: u64,
    blksize: u64,
    mode: u32,
    uid: u32,
    gid: u32,
    atime_sec: i64,
    atime_nsec: i64,
    mtime_sec: i64,
    mtime_nsec: i64,
    ctime_sec: i64,
    ctime_nsec: i64,
}

#[repr(C)]
struct Iovec {
    base: *mut c_void,
    len: usize,
}

const _: () = assert!(size_of::<StdStat>() == 120);
const _: () = assert!(size_of::<Iovec>() == 16);

unsafe extern "C" {
    fn slop_std_stat_path(path: *const c_char, follow: c_int, out: *mut StdStat) -> c_int;
    fn slop_std_stat_fd(fd: c_int, out: *mut StdStat) -> c_int;
    fn slop_std_open_opts(path: *const c_char, read: c_int, write: c_int, append: c_int,
                          truncate: c_int, create: c_int, create_new: c_int) -> c_int;
    fn slop_std_dup(fd: c_int) -> c_int;
    fn slop_std_opendir(path: *const c_char) -> *mut c_void;
    fn slop_std_next_dirent(dir: *mut c_void, name: *mut c_char, cap: usize,
                            dtype: *mut u8, ino: *mut u64) -> c_int;
    fn slop_std_closedir(dir: *mut c_void);
    fn slop_std_realpath(path: *const c_char, out: *mut c_char, size: usize) -> c_int;
    fn slop_std_chmod(path: *const c_char, mode: u32, follow: c_int) -> c_int;
    fn slop_std_set_times_path(path: *const c_char, follow: c_int, set_at: c_int,
                               at_sec: i64, at_nsec: i64, set_mt: c_int,
                               mt_sec: i64, mt_nsec: i64) -> c_int;
    fn slop_std_set_times_fd(fd: c_int, set_at: c_int, at_sec: i64, at_nsec: i64,
                             set_mt: c_int, mt_sec: i64, mt_nsec: i64) -> c_int;
    fn read(fd: c_int, buf: *mut c_void, count: usize) -> isize;
    fn write(fd: c_int, buf: *const c_void, count: usize) -> isize;
    fn readv(fd: c_int, iov: *const Iovec, count: c_int) -> isize;
    fn writev(fd: c_int, iov: *const Iovec, count: c_int) -> isize;
    fn close(fd: c_int) -> c_int;
    fn lseek(fd: c_int, offset: i64, whence: c_int) -> i64;
    fn ftruncate(fd: c_int, len: i64) -> c_int;
    fn fsync(fd: c_int) -> c_int;
    fn fdatasync(fd: c_int) -> c_int;
    fn fchmod(fd: c_int, mode: u32) -> c_int;
    fn flock(fd: c_int, op: c_int) -> c_int;
    #[link_name = "unlink"]
    fn c_unlink(path: *const c_char) -> c_int;
    #[link_name = "rename"]
    fn c_rename(old: *const c_char, new: *const c_char) -> c_int;
    fn mkdir(path: *const c_char, mode: u32) -> c_int;
    #[link_name = "rmdir"]
    fn c_rmdir(path: *const c_char) -> c_int;
    #[link_name = "symlink"]
    fn c_symlink(target: *const c_char, link: *const c_char) -> c_int;
    #[link_name = "link"]
    fn c_link(old: *const c_char, new: *const c_char) -> c_int;
    #[link_name = "readlink"]
    fn c_readlink(path: *const c_char, buf: *mut c_char, size: usize) -> isize;
}

fn path_cstring(path: &Path) -> io::Result<CString> {
    CString::new(path.as_os_str().as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "path contains NUL"))
}

fn os_from_bytes(bytes: &[u8]) -> OsString {
    // SAFETY: Slopinux uses the byte-string OsStr representation.
    unsafe { OsString::from_encoded_bytes_unchecked(bytes.to_vec()) }
}

fn errno_result(rc: c_int) -> io::Result<()> {
    if rc == 0 { Ok(()) } else { Err(io::Error::last_os_error()) }
}

#[derive(Clone)]
pub struct FileAttr {
    stat: StdStat,
}

impl FileAttr {
    pub fn size(&self) -> u64 { self.stat.size }
    pub fn perm(&self) -> FilePermissions { FilePermissions { mode: self.stat.mode } }
    pub fn file_type(&self) -> FileType { FileType { mode: self.stat.mode } }
    pub fn modified(&self) -> io::Result<SystemTime> {
        SystemTime::from_parts(self.stat.mtime_sec, self.stat.mtime_nsec as u32)
    }
    pub fn accessed(&self) -> io::Result<SystemTime> {
        SystemTime::from_parts(self.stat.atime_sec, self.stat.atime_nsec as u32)
    }
    pub fn created(&self) -> io::Result<SystemTime> {
        Err(io::const_error!(io::ErrorKind::Unsupported, "creation time is unavailable"))
    }
}

#[derive(Clone, PartialEq, Eq, Debug)]
pub struct FilePermissions {
    mode: u32,
}

impl FilePermissions {
    pub fn readonly(&self) -> bool { self.mode & 0o222 == 0 }
    pub fn set_readonly(&mut self, readonly: bool) {
        if readonly { self.mode &= !0o222; } else { self.mode |= 0o222; }
    }
}

#[derive(Copy, Clone, Debug, Default)]
pub struct FileTimes {
    access: Option<SystemTime>,
    modified: Option<SystemTime>,
}

impl FileTimes {
    pub fn set_accessed(&mut self, t: SystemTime) { self.access = Some(t); }
    pub fn set_modified(&mut self, t: SystemTime) { self.modified = Some(t); }
}

#[derive(Copy, Clone, PartialEq, Eq, Hash)]
pub struct FileType {
    mode: u32,
}

impl FileType {
    fn is_kind(mode: u32, kind: u32) -> bool { mode & 0o170000 == kind }
    pub fn is_dir(&self) -> bool { Self::is_kind(self.mode, 0o040000) }
    pub fn is_file(&self) -> bool { Self::is_kind(self.mode, 0o100000) }
    pub fn is_symlink(&self) -> bool { Self::is_kind(self.mode, 0o120000) }
}

impl fmt::Debug for FileType {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("FileType").field("mode", &self.mode).finish()
    }
}


#[derive(Clone, Debug)]
pub struct OpenOptions {
    read: bool,
    write: bool,
    append: bool,
    truncate: bool,
    create: bool,
    create_new: bool,
}

impl OpenOptions {
    pub fn new() -> OpenOptions {
        OpenOptions { read: false, write: false, append: false, truncate: false,
                      create: false, create_new: false }
    }
    pub fn read(&mut self, read: bool) { self.read = read; }
    pub fn write(&mut self, write: bool) { self.write = write; }
    pub fn append(&mut self, append: bool) { self.append = append; }
    pub fn truncate(&mut self, truncate: bool) { self.truncate = truncate; }
    pub fn create(&mut self, create: bool) { self.create = create; }
    pub fn create_new(&mut self, create_new: bool) { self.create_new = create_new; }
}

pub struct File {
    fd: c_int,
}

impl File {
    pub fn open(path: &Path, opts: &OpenOptions) -> io::Result<File> {
        let c_path = path_cstring(path)?;
        // SAFETY: c_path is NUL-terminated; flags follow the native open contract.
        let fd = unsafe {
            slop_std_open_opts(c_path.as_ptr(), opts.read as c_int, opts.write as c_int,
                               opts.append as c_int, opts.truncate as c_int,
                               opts.create as c_int, opts.create_new as c_int)
        };
        if fd < 0 { Err(io::Error::last_os_error()) } else { Ok(File { fd }) }
    }

    pub(crate) fn raw_fd(&self) -> c_int { self.fd }

    pub fn file_attr(&self) -> io::Result<FileAttr> {
        let mut stat = StdStat { dev: 0, ino: 0, nlink: 0, rdev: 0, size: 0, blocks: 0,
            blksize: 0, mode: 0, uid: 0, gid: 0, atime_sec: 0, atime_nsec: 0,
            mtime_sec: 0, mtime_nsec: 0, ctime_sec: 0, ctime_nsec: 0 };
        // SAFETY: stat is a valid output buffer for this call.
        if unsafe { slop_std_stat_fd(self.fd, &mut stat) } != 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(FileAttr { stat })
    }

    pub fn fsync(&self) -> io::Result<()> {
        // SAFETY: fsync only reads the descriptor.
        errno_result(unsafe { fsync(self.fd) })
    }
    pub fn datasync(&self) -> io::Result<()> {
        // SAFETY: fdatasync only reads the descriptor.
        errno_result(unsafe { fdatasync(self.fd) })
    }
    pub fn lock(&self) -> io::Result<()> {
        // SAFETY: flock acts on this borrowed descriptor.
        errno_result(unsafe { flock(self.fd, LOCK_EX) })
    }
    pub fn lock_shared(&self) -> io::Result<()> {
        // SAFETY: flock acts on this borrowed descriptor.
        errno_result(unsafe { flock(self.fd, LOCK_SH) })
    }
    pub fn try_lock(&self) -> Result<(), TryLockError> {
        match self.try_lock_mode(LOCK_EX) {
            Ok(()) => Ok(()),
            Err(err) if err.kind() == io::ErrorKind::WouldBlock => Err(TryLockError::WouldBlock),
            Err(err) => Err(TryLockError::Error(err)),
        }
    }
    pub fn try_lock_shared(&self) -> Result<(), TryLockError> {
        match self.try_lock_mode(LOCK_SH) {
            Ok(()) => Ok(()),
            Err(err) if err.kind() == io::ErrorKind::WouldBlock => Err(TryLockError::WouldBlock),
            Err(err) => Err(TryLockError::Error(err)),
        }
    }
    fn try_lock_mode(&self, op: c_int) -> io::Result<()> {
        // SAFETY: LOCK_NB prevents blocking; the fd remains owned by self.
        errno_result(unsafe { flock(self.fd, op | LOCK_NB) })
    }
    pub fn unlock(&self) -> io::Result<()> {
        // SAFETY: flock acts on this borrowed descriptor.
        errno_result(unsafe { flock(self.fd, LOCK_UN) })
    }
    pub fn truncate(&self, size: u64) -> io::Result<()> {
        let len = i64::try_from(size)
            .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "size too large"))?;
        // SAFETY: ftruncate acts on this descriptor.
        errno_result(unsafe { ftruncate(self.fd, len) })
    }

    pub fn read(&self, buf: &mut [u8]) -> io::Result<usize> {
        // SAFETY: buf is writable for its length.
        let n = unsafe { read(self.fd, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }
    pub fn read_vectored(&self, bufs: &mut [IoSliceMut<'_>]) -> io::Result<usize> {
        let mut iov = Vec::with_capacity(bufs.len().min(1024));
        for buf in bufs.iter_mut().take(1024) {
            iov.push(Iovec { base: buf.as_mut_ptr().cast(), len: buf.len() });
        }
        // SAFETY: iov describes live writable slices for this call.
        let n = unsafe { readv(self.fd, iov.as_ptr(), iov.len() as c_int) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }
    pub fn is_read_vectored(&self) -> bool { true }
    pub fn read_buf(&self, mut cursor: BorrowedCursor<'_, u8>) -> io::Result<()> {
        let buf = cursor.ensure_init();
        let n = self.read(buf)?;
        cursor.advance_checked(n);
        Ok(())
    }
    pub fn write(&self, buf: &[u8]) -> io::Result<usize> {
        // SAFETY: buf is readable for its length.
        let n = unsafe { write(self.fd, buf.as_ptr().cast(), buf.len()) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }
    pub fn write_vectored(&self, bufs: &[IoSlice<'_>]) -> io::Result<usize> {
        let mut iov = Vec::with_capacity(bufs.len().min(1024));
        for buf in bufs.iter().take(1024) {
            iov.push(Iovec { base: buf.as_ptr().cast_mut().cast(), len: buf.len() });
        }
        // SAFETY: iov describes live readable slices for this call.
        let n = unsafe { writev(self.fd, iov.as_ptr(), iov.len() as c_int) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }
    pub fn is_write_vectored(&self) -> bool { true }
    pub fn flush(&self) -> io::Result<()> { Ok(()) }
    pub fn seek(&self, pos: SeekFrom) -> io::Result<u64> {
        let (off, whence) = match pos {
            SeekFrom::Start(n) => {
                let n = i64::try_from(n).map_err(|_| io::const_error!(
                    io::ErrorKind::InvalidInput, "invalid seek position"))?;
                (n, SEEK_SET)
            }
            SeekFrom::Current(n) => (n, SEEK_CUR),
            SeekFrom::End(n) => (n, SEEK_END),
        };
        // SAFETY: lseek acts on this descriptor.
        let ret = unsafe { lseek(self.fd, off, whence) };
        if ret < 0 { Err(io::Error::last_os_error()) } else { Ok(ret as u64) }
    }
    pub fn size(&self) -> Option<io::Result<u64>> {
        Some(self.file_attr().map(|attr| attr.size()))
    }
    pub fn tell(&self) -> io::Result<u64> {
        // SAFETY: lseek with SEEK_CUR reads the current position.
        let ret = unsafe { lseek(self.fd, 0, SEEK_CUR) };
        if ret < 0 { Err(io::Error::last_os_error()) } else { Ok(ret as u64) }
    }
    pub fn duplicate(&self) -> io::Result<File> {
        // SAFETY: duplicates the live descriptor with close-on-exec.
        let fd = unsafe { slop_std_dup(self.fd) };
        if fd < 0 { Err(io::Error::last_os_error()) } else { Ok(File { fd }) }
    }
    pub fn set_permissions(&self, perm: FilePermissions) -> io::Result<()> {
        // SAFETY: fchmod acts on this descriptor.
        errno_result(unsafe { fchmod(self.fd, perm.mode) })
    }
    pub fn set_times(&self, times: FileTimes) -> io::Result<()> {
        let (set_at, at_sec, at_nsec) = match times.access {
            Some(t) => { let (s, n) = t.to_parts(); (1, s, n as i64) }
            None => (0, 0, UTIME_OMIT),
        };
        let (set_mt, mt_sec, mt_nsec) = match times.modified {
            Some(t) => { let (s, n) = t.to_parts(); (1, s, n as i64) }
            None => (0, 0, UTIME_OMIT),
        };
        // SAFETY: the flags and timespec-like arguments are validated above.
        errno_result(unsafe {
            slop_std_set_times_fd(self.fd, set_at, at_sec, at_nsec,
                                  set_mt, mt_sec, mt_nsec)
        })
    }
}

impl Drop for File {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: File owns this descriptor.
            unsafe { close(self.fd); }
        }
    }
}

impl fmt::Debug for File {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("File").field("fd", &self.fd).finish()
    }
}

pub struct DirEntry {
    parent: PathBuf,
    name: OsString,
    dtype: u8,
}

impl DirEntry {
    pub fn path(&self) -> PathBuf { self.parent.join(&self.name) }
    pub fn file_name(&self) -> OsString { self.name.clone() }
    pub fn metadata(&self) -> io::Result<FileAttr> { lstat(&self.path()) }
    pub fn file_type(&self) -> io::Result<FileType> {
        let kind = match self.dtype {
            1 => 0o010000, 2 => 0o020000, 4 => 0o040000, 6 => 0o060000,
            8 => 0o100000, 10 => 0o120000, 12 => 0o140000, _ => 0,
        };
        if kind != 0 {
            return Ok(FileType { mode: kind });
        }
        lstat(&self.path()).map(|attr| attr.file_type())
    }
}

pub struct ReadDir {
    handle: *mut c_void,
    path: PathBuf,
}

// SAFETY: the stream is exclusively owned, has no thread affinity, and
// next and drop both require exclusive access. Shared references only
// expose the path for Debug. Entries own copies of their names.
unsafe impl Send for ReadDir {}
unsafe impl Sync for ReadDir {}

impl fmt::Debug for ReadDir {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("ReadDir").field("path", &self.path).finish()
    }
}

impl Iterator for ReadDir {
    type Item = io::Result<DirEntry>;
    fn next(&mut self) -> Option<io::Result<DirEntry>> {
        if self.handle.is_null() { return None; }
        let mut name = [0 as c_char; 256];
        let mut dtype = 0u8;
        let mut ino = 0u64;
        // SAFETY: name is a writable 256-byte buffer and handle is owned.
        let rc = unsafe {
            slop_std_next_dirent(self.handle, name.as_mut_ptr(), name.len(), &mut dtype, &mut ino)
        };
        if rc <= 0 {
            let result = (rc < 0).then(|| Err(io::Error::last_os_error()));
            // SAFETY: consume our handle exactly once, including on error.
            unsafe { slop_std_closedir(self.handle); }
            self.handle = core::ptr::null_mut();
            return result;
        }
        let len = name.iter().position(|&b| b == 0).unwrap_or(name.len());
        let bytes: Vec<u8> = name[..len].iter().map(|&b| b as u8).collect();
        let _ = ino;
        Some(Ok(DirEntry {
            parent: self.path.clone(),
            name: os_from_bytes(&bytes),
            dtype,
        }))
    }
}

impl Drop for ReadDir {
    fn drop(&mut self) {
        if !self.handle.is_null() {
            // SAFETY: ReadDir owns the directory handle.
            unsafe { slop_std_closedir(self.handle); }
        }
    }
}

#[derive(Debug)]
pub struct DirBuilder;

impl DirBuilder {
    pub fn new() -> DirBuilder { DirBuilder }
    pub fn mkdir(&self, path: &Path) -> io::Result<()> {
        let c = path_cstring(path)?;
        // SAFETY: c is a valid path; mode follows the process umask.
        errno_result(unsafe { mkdir(c.as_ptr(), 0o777) })
    }
}

pub fn readdir(path: &Path) -> io::Result<ReadDir> {
    let c = path_cstring(path)?;
    // SAFETY: c is a valid path string and opendir copies what it needs.
    let handle = unsafe { slop_std_opendir(c.as_ptr()) };
    if handle.is_null() {
        return Err(io::Error::last_os_error());
    }
    Ok(ReadDir { handle, path: path.to_path_buf() })
}

pub fn unlink(path: &Path) -> io::Result<()> {
    let c = path_cstring(path)?;
    // SAFETY: c is NUL-terminated.
    errno_result(unsafe { c_unlink(c.as_ptr()) })
}

pub fn rename(old: &Path, new: &Path) -> io::Result<()> {
    let a = path_cstring(old)?;
    let b = path_cstring(new)?;
    // SAFETY: both paths are NUL-terminated for this call.
    errno_result(unsafe { c_rename(a.as_ptr(), b.as_ptr()) })
}

pub fn rmdir(path: &Path) -> io::Result<()> {
    let c = path_cstring(path)?;
    // SAFETY: c is NUL-terminated.
    errno_result(unsafe { c_rmdir(c.as_ptr()) })
}

pub fn readlink(path: &Path) -> io::Result<PathBuf> {
    let c = path_cstring(path)?;
    let mut size = 4096usize;
    loop {
        let mut buf = vec![0u8; size];
        // SAFETY: buf is writable for size bytes.
        let n = unsafe { c_readlink(c.as_ptr(), buf.as_mut_ptr().cast(), size) };
        if n < 0 { return Err(io::Error::last_os_error()); }
        if (n as usize) < size {
            buf.truncate(n as usize);
            return Ok(PathBuf::from(os_from_bytes(&buf)));
        }
        if size >= 65536 {
            return Err(io::const_error!(io::ErrorKind::InvalidInput, "link target too long"));
        }
        size *= 2;
    }
}

pub fn symlink(original: &Path, link: &Path) -> io::Result<()> {
    let a = path_cstring(original)?;
    let b = path_cstring(link)?;
    // SAFETY: both paths are NUL-terminated.
    errno_result(unsafe { c_symlink(a.as_ptr(), b.as_ptr()) })
}

pub fn link(src: &Path, dst: &Path) -> io::Result<()> {
    let a = path_cstring(src)?;
    let b = path_cstring(dst)?;
    // SAFETY: both paths are NUL-terminated.
    errno_result(unsafe { c_link(a.as_ptr(), b.as_ptr()) })
}

pub fn stat(path: &Path) -> io::Result<FileAttr> {
    let c = path_cstring(path)?;
    let mut stat = StdStat { dev: 0, ino: 0, nlink: 0, rdev: 0, size: 0, blocks: 0,
        blksize: 0, mode: 0, uid: 0, gid: 0, atime_sec: 0, atime_nsec: 0,
        mtime_sec: 0, mtime_nsec: 0, ctime_sec: 0, ctime_nsec: 0 };
    // SAFETY: stat is a valid output buffer.
    if unsafe { slop_std_stat_path(c.as_ptr(), 1, &mut stat) } != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(FileAttr { stat })
}

pub fn lstat(path: &Path) -> io::Result<FileAttr> {
    let c = path_cstring(path)?;
    let mut stat = StdStat { dev: 0, ino: 0, nlink: 0, rdev: 0, size: 0, blocks: 0,
        blksize: 0, mode: 0, uid: 0, gid: 0, atime_sec: 0, atime_nsec: 0,
        mtime_sec: 0, mtime_nsec: 0, ctime_sec: 0, ctime_nsec: 0 };
    // SAFETY: stat is a valid output buffer.
    if unsafe { slop_std_stat_path(c.as_ptr(), 0, &mut stat) } != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(FileAttr { stat })
}

pub fn canonicalize(path: &Path) -> io::Result<PathBuf> {
    let c = path_cstring(path)?;
    let mut buf = [0u8; 4096];
    // SAFETY: buf has at least 4096 bytes as required by realpath.
    if unsafe { slop_std_realpath(c.as_ptr(), buf.as_mut_ptr().cast(), buf.len()) } != 0 {
        return Err(io::Error::last_os_error());
    }
    let len = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
    Ok(PathBuf::from(os_from_bytes(&buf[..len])))
}

pub fn set_perm(path: &Path, perm: FilePermissions) -> io::Result<()> {
    let c = path_cstring(path)?;
    // SAFETY: c is NUL-terminated; mode comes from metadata or caller.
    errno_result(unsafe { slop_std_chmod(c.as_ptr(), perm.mode, 1) })
}

pub fn set_perm_nofollow(path: &Path, _perm: FilePermissions) -> io::Result<()> {
    let _ = path;
    Err(io::const_error!(io::ErrorKind::Unsupported, "no-follow chmod is unavailable"))
}

pub fn set_times(path: &Path, times: FileTimes) -> io::Result<()> {
    let c = path_cstring(path)?;
    let (set_at, at_sec, at_nsec) = match times.access {
        Some(t) => { let (s, n) = t.to_parts(); (1, s, n as i64) }
        None => (0, 0, UTIME_OMIT),
    };
    let (set_mt, mt_sec, mt_nsec) = match times.modified {
        Some(t) => { let (s, n) = t.to_parts(); (1, s, n as i64) }
        None => (0, 0, UTIME_OMIT),
    };
    // SAFETY: c is NUL-terminated and the flags select the requested timestamps.
    errno_result(unsafe {
        slop_std_set_times_path(c.as_ptr(), 1, set_at, at_sec, at_nsec,
                                set_mt, mt_sec, mt_nsec)
    })
}

pub fn set_times_nofollow(path: &Path, _times: FileTimes) -> io::Result<()> {
    let _ = path;
    Err(io::const_error!(io::ErrorKind::Unsupported, "no-follow timestamps are unavailable"))
}

pub fn exists(path: &Path) -> io::Result<bool> {
    crate::sys::fs::common::exists(path)
}

pub fn remove_dir_all(path: &Path) -> io::Result<()> {
    crate::sys::fs::common::remove_dir_all(path)
}

pub fn copy(from: &Path, to: &Path) -> io::Result<u64> {
    crate::sys::fs::common::copy(from, to)
}
