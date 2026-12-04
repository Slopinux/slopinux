//! Files, directories and mounts: `stat`, directory reading, links, permissions,
//! times, `mount`/`umount2` and `statfs` (D-019).
//!
//! Kernel structures are defined here with the x86_64 Linux layout (D-006); their
//! sizes and the offsets the code depends on are checked at compile time.

use core::mem::{offset_of, size_of, MaybeUninit};

use crate::arch::{
    syscall0, syscall1, syscall2, syscall3, syscall4, syscall5, SYS_ACCESS, SYS_CHDIR, SYS_CHMOD,
    SYS_CHOWN, SYS_FSTAT, SYS_FSTATFS, SYS_GETCWD, SYS_GETDENTS64, SYS_LINK, SYS_LSTAT,
    SYS_MKDIR, SYS_MKNOD, SYS_MOUNT, SYS_READLINK, SYS_RENAME, SYS_RMDIR, SYS_STAT, SYS_STATFS,
    SYS_SYMLINK, SYS_SYNC, SYS_UMASK, SYS_UMOUNT2, SYS_UNLINK, SYS_UTIMENSAT,
};
use crate::cstr::with_path;
use crate::errno::{check, Errno, Result};
use crate::fd::{self, Fd, O_CLOEXEC, O_DIRECTORY, O_RDONLY};
use crate::time::Timespec;

// File type bits of `st_mode` (inode(7)).
pub const S_IFMT: u32 = 0o170000;
pub const S_IFSOCK: u32 = 0o140000;
pub const S_IFLNK: u32 = 0o120000;
pub const S_IFREG: u32 = 0o100000;
pub const S_IFBLK: u32 = 0o060000;
pub const S_IFDIR: u32 = 0o040000;
pub const S_IFCHR: u32 = 0o020000;
pub const S_IFIFO: u32 = 0o010000;

// Permission bits.
pub const S_ISUID: u32 = 0o4000;
pub const S_ISGID: u32 = 0o2000;
pub const S_ISVTX: u32 = 0o1000;
pub const S_IRWXU: u32 = 0o700;
pub const S_IRUSR: u32 = 0o400;
pub const S_IWUSR: u32 = 0o200;
pub const S_IXUSR: u32 = 0o100;
pub const S_IRWXG: u32 = 0o070;
pub const S_IRGRP: u32 = 0o040;
pub const S_IWGRP: u32 = 0o020;
pub const S_IXGRP: u32 = 0o010;
pub const S_IRWXO: u32 = 0o007;
pub const S_IROTH: u32 = 0o004;
pub const S_IWOTH: u32 = 0o002;
pub const S_IXOTH: u32 = 0o001;

// access(2) modes: test for existence, or for read/write/execute permission.
pub const F_OK: i32 = 0;
pub const X_OK: i32 = 1;
pub const W_OK: i32 = 2;
pub const R_OK: i32 = 4;

// utimensat(2) special `tv_nsec` values.
pub const UTIME_NOW: i64 = (1 << 30) - 1;
pub const UTIME_OMIT: i64 = (1 << 30) - 2;

/// The x86_64 Linux `struct stat` filled by stat(2), fstat(2) and lstat(2): 144
/// bytes, layout fixed by the kernel ABI.
#[repr(C)]
#[derive(Copy, Clone, Debug)]
pub struct Stat {
    pub st_dev: u64,
    pub st_ino: u64,
    pub st_nlink: u64,
    pub st_mode: u32,
    pub st_uid: u32,
    pub st_gid: u32,
    pad0: u32,
    pub st_rdev: u64,
    pub st_size: i64,
    pub st_blksize: i64,
    pub st_blocks: i64,
    pub st_atim: Timespec,
    pub st_mtim: Timespec,
    pub st_ctim: Timespec,
    reserved: [i64; 3],
}

const _: () = assert!(size_of::<Stat>() == 144);
const _: () = assert!(offset_of!(Stat, st_mode) == 24);
const _: () = assert!(offset_of!(Stat, st_rdev) == 40);
const _: () = assert!(offset_of!(Stat, st_size) == 48);
const _: () = assert!(offset_of!(Stat, st_atim) == 72);
const _: () = assert!(offset_of!(Stat, st_ctim) == 104);

impl Stat {
    /// The file type bits of `st_mode`.
    pub fn file_type(&self) -> u32 {
        self.st_mode & S_IFMT
    }
    pub fn is_file(&self) -> bool {
        self.file_type() == S_IFREG
    }
    pub fn is_dir(&self) -> bool {
        self.file_type() == S_IFDIR
    }
    pub fn is_symlink(&self) -> bool {
        self.file_type() == S_IFLNK
    }
    pub fn is_char_device(&self) -> bool {
        self.file_type() == S_IFCHR
    }
    pub fn is_block_device(&self) -> bool {
        self.file_type() == S_IFBLK
    }
    pub fn is_fifo(&self) -> bool {
        self.file_type() == S_IFIFO
    }
    pub fn is_socket(&self) -> bool {
        self.file_type() == S_IFSOCK
    }
}

/// Major number of a Linux `dev_t` (makedev(3)).
pub fn dev_major(dev: u64) -> u32 {
    (((dev >> 8) & 0xfff) | ((dev >> 32) & !0xfff)) as u32
}

/// Minor number of a Linux `dev_t`.
pub fn dev_minor(dev: u64) -> u32 {
    ((dev & 0xff) | ((dev >> 12) & !0xff)) as u32
}

/// Builds a Linux `dev_t` from major and minor numbers.
pub fn makedev(major: u32, minor: u32) -> u64 {
    let (major, minor) = (u64::from(major), u64::from(minor));
    ((major & 0xfff) << 8) | (minor & 0xff) | ((major & !0xfff) << 32) | ((minor & !0xff) << 12)
}

fn stat_with(number: usize, path: &[u8]) -> Result<Stat> {
    with_path(path, |p| {
        let mut st = MaybeUninit::<Stat>::uninit();
        // SAFETY: the kernel fills all 144 bytes of `st` on success.
        check(unsafe { syscall2(number, p as usize, st.as_mut_ptr() as usize) })?;
        // SAFETY: the call succeeded, so the structure is initialised.
        Ok(unsafe { st.assume_init() })
    })
}

/// Status of the file `path` names, following symbolic links.
pub fn stat(path: &[u8]) -> Result<Stat> {
    stat_with(SYS_STAT, path)
}

/// Status of `path` itself: a final symbolic link is not followed.
pub fn lstat(path: &[u8]) -> Result<Stat> {
    stat_with(SYS_LSTAT, path)
}

/// Status of the open file `fd`.
pub fn fstat(fd: Fd) -> Result<Stat> {
    let mut st = MaybeUninit::<Stat>::uninit();
    // SAFETY: the kernel fills all 144 bytes of `st` on success.
    check(unsafe { syscall2(SYS_FSTAT, fd as usize, st.as_mut_ptr() as usize) })?;
    // SAFETY: the call succeeded, so the structure is initialised.
    Ok(unsafe { st.assume_init() })
}

fn path_call1(number: usize, path: &[u8]) -> Result<()> {
    // SAFETY: `p` is a NUL-terminated path valid for the call.
    with_path(path, |p| check(unsafe { syscall1(number, p as usize) }).map(|_| ()))
}

fn path_call2(number: usize, path: &[u8], arg: usize) -> Result<()> {
    // SAFETY: `p` is a NUL-terminated path valid for the call.
    with_path(path, |p| check(unsafe { syscall2(number, p as usize, arg) }).map(|_| ()))
}

fn two_path_call(number: usize, first: &[u8], second: &[u8]) -> Result<()> {
    with_path(first, |a| {
        with_path(second, |b| {
            // SAFETY: both pointers are NUL-terminated paths valid for the call.
            check(unsafe { syscall2(number, a as usize, b as usize) }).map(|_| ())
        })
    })
}

pub fn chdir(path: &[u8]) -> Result<()> {
    path_call1(SYS_CHDIR, path)
}

pub fn mkdir(path: &[u8], mode: u32) -> Result<()> {
    path_call2(SYS_MKDIR, path, mode as usize)
}

pub fn rmdir(path: &[u8]) -> Result<()> {
    path_call1(SYS_RMDIR, path)
}

pub fn unlink(path: &[u8]) -> Result<()> {
    path_call1(SYS_UNLINK, path)
}

pub fn chmod(path: &[u8], mode: u32) -> Result<()> {
    path_call2(SYS_CHMOD, path, mode as usize)
}

/// Checks `path` against the real user and group IDs (access(2)).
pub fn access(path: &[u8], mode: i32) -> Result<()> {
    path_call2(SYS_ACCESS, path, mode as usize)
}

pub fn chown(path: &[u8], owner: u32, group: u32) -> Result<()> {
    with_path(path, |p| {
        // SAFETY: `p` is a NUL-terminated path valid for the call.
        check(unsafe { syscall3(SYS_CHOWN, p as usize, owner as usize, group as usize) })
            .map(|_| ())
    })
}

/// Creates a filesystem node. The kernel takes the device number as 32 bits (major
/// below 4096, minor below 2^20); a larger `dev` fails with `EINVAL` instead of being
/// cut down to a different device.
pub fn mknod(path: &[u8], mode: u32, dev: u64) -> Result<()> {
    let dev = u32::try_from(dev).map_err(|_| Errno::EINVAL)?;
    with_path(path, |p| {
        // SAFETY: `p` is a NUL-terminated path valid for the call.
        check(unsafe { syscall3(SYS_MKNOD, p as usize, mode as usize, dev as usize) }).map(|_| ())
    })
}

pub fn rename(oldpath: &[u8], newpath: &[u8]) -> Result<()> {
    two_path_call(SYS_RENAME, oldpath, newpath)
}

/// Creates the hard link `newpath` to `oldpath`.
pub fn link(oldpath: &[u8], newpath: &[u8]) -> Result<()> {
    two_path_call(SYS_LINK, oldpath, newpath)
}

/// Creates the symbolic link `linkpath` containing `target`.
pub fn symlink(target: &[u8], linkpath: &[u8]) -> Result<()> {
    two_path_call(SYS_SYMLINK, target, linkpath)
}

/// Reads the contents of the symbolic link `path` into `buf` and returns the number
/// of bytes stored. The result is not NUL-terminated and is silently truncated to
/// `buf.len()` (readlink(2)).
pub fn readlink(path: &[u8], buf: &mut [u8]) -> Result<usize> {
    with_path(path, |p| {
        // SAFETY: the kernel writes at most buf.len() bytes into buf.
        check(unsafe {
            syscall3(SYS_READLINK, p as usize, buf.as_mut_ptr() as usize, buf.len())
        })
    })
}

/// Stores the current directory in `buf` and returns it without the terminating NUL.
/// Fails with `ERANGE` when `buf` is too small.
pub fn getcwd(buf: &mut [u8]) -> Result<&[u8]> {
    // SAFETY: the kernel writes at most buf.len() bytes, including a terminator.
    let len = check(unsafe { syscall2(SYS_GETCWD, buf.as_mut_ptr() as usize, buf.len()) })?;
    // The kernel returns the length including the NUL.
    Ok(&buf[..len.saturating_sub(1)])
}

/// Sets the file mode creation mask and returns the previous one. Cannot fail.
pub fn umask(mask: u32) -> u32 {
    // SAFETY: umask takes one integer.
    (unsafe { syscall1(SYS_UMASK, mask as usize) }) as u32
}

/// Commits all filesystem caches to disk. Cannot fail.
pub fn sync() {
    // SAFETY: sync takes no arguments.
    unsafe { syscall0(SYS_SYNC) };
}

/// Sets the access and modification times of `path` (relative to `dirfd`, usually
/// `AT_FDCWD`) to `times[0]` and `times[1]`; `None` sets both to the current time.
/// `tv_nsec` may be `UTIME_NOW` or `UTIME_OMIT`.
pub fn utimensat(dirfd: Fd, path: &[u8], times: Option<&[Timespec; 2]>, flags: i32) -> Result<()> {
    with_path(path, |p| {
        let times_ptr = times.map_or(core::ptr::null(), |t| t.as_ptr());
        // SAFETY: `p` is a valid path and `times_ptr` is null or two Timespecs.
        check(unsafe {
            syscall4(SYS_UTIMENSAT, dirfd as usize, p as usize, times_ptr as usize, flags as usize)
        })
        .map(|_| ())
    })
}

// Mount flags and operations (mount(2), umount(2)).
pub const MS_RDONLY: u64 = 1;
pub const MS_NOSUID: u64 = 2;
pub const MS_NODEV: u64 = 4;
pub const MS_NOEXEC: u64 = 8;
pub const MS_SYNCHRONOUS: u64 = 16;
pub const MS_REMOUNT: u64 = 32;
pub const MS_MANDLOCK: u64 = 64;
pub const MS_DIRSYNC: u64 = 128;
pub const MS_NOATIME: u64 = 1024;
pub const MS_NODIRATIME: u64 = 2048;
pub const MS_BIND: u64 = 4096;
pub const MS_MOVE: u64 = 8192;
pub const MS_REC: u64 = 16384;
pub const MS_SILENT: u64 = 32768;
pub const MS_PRIVATE: u64 = 1 << 18;
pub const MS_SLAVE: u64 = 1 << 19;
pub const MS_SHARED: u64 = 1 << 20;
pub const MS_RELATIME: u64 = 1 << 21;
pub const MS_STRICTATIME: u64 = 1 << 24;

pub const MNT_FORCE: i32 = 1;
pub const MNT_DETACH: i32 = 2;
pub const MNT_EXPIRE: i32 = 4;
pub const UMOUNT_NOFOLLOW: i32 = 8;

/// Mounts `source` on `target` as `fstype` with `flags` and an optional
/// filesystem-specific data string.
pub fn mount(
    source: &[u8],
    target: &[u8],
    fstype: &[u8],
    flags: u64,
    data: Option<&[u8]>,
) -> Result<()> {
    mount_with_type(source, target, Some(fstype), flags, data)
}

/// [`mount`] with an optional filesystem type: `None` passes a null pointer, which
/// the kernel accepts for operations that ignore the type (`MS_BIND`, `MS_MOVE`,
/// `MS_REMOUNT`, propagation changes) and rejects with `EINVAL` for a new mount.
pub fn mount_with_type(
    source: &[u8],
    target: &[u8],
    fstype: Option<&[u8]>,
    flags: u64,
    data: Option<&[u8]>,
) -> Result<()> {
    with_path(source, |src| {
        with_path(target, |tgt| {
            let call = |fst: *const u8| {
                let call_data = |data_ptr: *const u8| {
                    // SAFETY: every pointer is a NUL-terminated string valid for the
                    // call, or null for the type and the data.
                    check(unsafe {
                        syscall5(
                            SYS_MOUNT,
                            src as usize,
                            tgt as usize,
                            fst as usize,
                            flags as usize,
                            data_ptr as usize,
                        )
                    })
                    .map(|_| ())
                };
                match data {
                    Some(data) => with_path(data, call_data),
                    None => call_data(core::ptr::null()),
                }
            };
            match fstype {
                Some(fstype) => with_path(fstype, call),
                None => call(core::ptr::null()),
            }
        })
    })
}

pub fn umount2(target: &[u8], flags: i32) -> Result<()> {
    path_call2(SYS_UMOUNT2, target, flags as usize)
}

/// Filesystem statistics (statfs(2), fstatfs(2)): the x86_64 Linux `struct statfs`,
/// 120 bytes.
#[repr(C)]
#[derive(Copy, Clone, Debug)]
pub struct Statfs {
    pub f_type: i64,
    pub f_bsize: i64,
    pub f_blocks: u64,
    pub f_bfree: u64,
    pub f_bavail: u64,
    pub f_files: u64,
    pub f_ffree: u64,
    pub f_fsid: [i32; 2],
    pub f_namelen: i64,
    pub f_frsize: i64,
    pub f_flags: i64,
    pub f_spare: [i64; 4],
}

const _: () = assert!(size_of::<Statfs>() == 120);

pub fn statfs(path: &[u8]) -> Result<Statfs> {
    with_path(path, |p| {
        let mut st = MaybeUninit::<Statfs>::uninit();
        // SAFETY: the kernel fills all 120 bytes of `st` on success.
        check(unsafe { syscall2(SYS_STATFS, p as usize, st.as_mut_ptr() as usize) })?;
        // SAFETY: the call succeeded, so the structure is initialised.
        Ok(unsafe { st.assume_init() })
    })
}

pub fn fstatfs(fd: Fd) -> Result<Statfs> {
    let mut st = MaybeUninit::<Statfs>::uninit();
    // SAFETY: the kernel fills all 120 bytes of `st` on success.
    check(unsafe { syscall2(SYS_FSTATFS, fd as usize, st.as_mut_ptr() as usize) })?;
    // SAFETY: the call succeeded, so the structure is initialised.
    Ok(unsafe { st.assume_init() })
}

// Directory entry types (`d_type`, getdents64(2)).
pub const DT_UNKNOWN: u8 = 0;
pub const DT_FIFO: u8 = 1;
pub const DT_CHR: u8 = 2;
pub const DT_DIR: u8 = 4;
pub const DT_BLK: u8 = 6;
pub const DT_REG: u8 = 8;
pub const DT_LNK: u8 = 10;
pub const DT_SOCK: u8 = 12;

const DIR_BUFFER_SIZE: usize = 4096;

/// Offset of `d_name` in the kernel's `struct linux_dirent64`:
/// `d_ino` (8), `d_off` (8), `d_reclen` (2), `d_type` (1).
const DIRENT_NAME_OFFSET: usize = 19;

/// One directory entry. The name borrows the reader's buffer and is valid until the
/// next call to [`ReadDir::next_entry`].
#[derive(Copy, Clone, Debug)]
pub struct DirEntry<'a> {
    pub ino: u64,
    /// One of the `DT_*` constants; `DT_UNKNOWN` if the filesystem does not say.
    pub file_type: u8,
    pub name: &'a [u8],
}

/// Reads a directory through getdents64(2). Directory contents are hostile input:
/// every record length is bounds-checked before it is used.
pub struct ReadDir {
    fd: Fd,
    pos: usize,
    len: usize,
    buf: [u8; DIR_BUFFER_SIZE],
}

impl ReadDir {
    /// Opens the directory `path` (with `O_CLOEXEC`).
    pub fn open(path: &[u8]) -> Result<ReadDir> {
        let fd = fd::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0)?;
        Ok(ReadDir { fd, pos: 0, len: 0, buf: [0; DIR_BUFFER_SIZE] })
    }

    /// The directory's file descriptor.
    pub fn fd(&self) -> Fd {
        self.fd
    }

    /// The next entry, `.` and `..` included, or `None` at the end. A malformed
    /// record fails with `EIO`.
    pub fn next_entry(&mut self) -> Result<Option<DirEntry<'_>>> {
        while self.pos >= self.len {
            // SAFETY: the kernel writes at most buf.len() bytes into buf.
            let got = check(unsafe {
                syscall3(SYS_GETDENTS64, self.fd as usize, self.buf.as_mut_ptr() as usize, self.buf.len())
            })?;
            if got == 0 {
                return Ok(None);
            }
            self.pos = 0;
            self.len = got.min(self.buf.len());
        }
        let record = &self.buf[self.pos..self.len];
        if record.len() < DIRENT_NAME_OFFSET + 1 {
            return Err(Errno::EIO);
        }
        let reclen = usize::from(u16::from_ne_bytes([record[16], record[17]]));
        if reclen < DIRENT_NAME_OFFSET + 1 || reclen > record.len() {
            return Err(Errno::EIO);
        }
        let mut ino = [0u8; 8];
        ino.copy_from_slice(&record[..8]);
        let record = &record[..reclen];
        let name = crate::cstr::until_nul(&record[DIRENT_NAME_OFFSET..]);
        self.pos += reclen;
        Ok(Some(DirEntry { ino: u64::from_ne_bytes(ino), file_type: record[18], name }))
    }

    /// Closes the directory, reporting the result. Dropping it closes it too.
    pub fn close(self) -> Result<()> {
        let fd = self.fd;
        core::mem::forget(self);
        fd::close(fd)
    }
}

impl Drop for ReadDir {
    fn drop(&mut self) {
        let _ = fd::close(self.fd);
    }
}
