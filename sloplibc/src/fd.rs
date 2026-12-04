//! File descriptors: thin wrappers over `open`, `read`, `write`, `close`, `lseek`,
//! `dup2`, `pipe2`, `fcntl` and `flock`.
//!
//! None of these retries on `EINTR` except [`write_all`]; callers that need that loop
//! themselves (the streams in [`crate::io`] do).

use crate::arch::{
    syscall1, syscall2, syscall3, SYS_CLOSE, SYS_DUP2, SYS_FCNTL, SYS_FLOCK, SYS_LSEEK,
    SYS_MEMFD_CREATE, SYS_OPEN, SYS_PIPE2, SYS_READ, SYS_WRITE,
};
use crate::cstr::with_path;
use crate::errno::{check, Errno, Result};

/// A file descriptor number.
pub type Fd = i32;

pub const STDIN: Fd = 0;
pub const STDOUT: Fd = 1;
pub const STDERR: Fd = 2;

// open(2) flags. Values are the x86_64 Linux ABI (octal, as in open(2) and the
// kernel's generic fcntl flag definitions); defined here instead of UAPI headers
// (D-006).
pub const O_RDONLY: i32 = 0o0;
pub const O_WRONLY: i32 = 0o1;
pub const O_RDWR: i32 = 0o2;
pub const O_ACCMODE: i32 = 0o3;
pub const O_CREAT: i32 = 0o100;
pub const O_EXCL: i32 = 0o200;
pub const O_NOCTTY: i32 = 0o400;
pub const O_TRUNC: i32 = 0o1000;
pub const O_APPEND: i32 = 0o2000;
pub const O_NONBLOCK: i32 = 0o4000;
pub const O_DIRECTORY: i32 = 0o200000;
pub const O_NOFOLLOW: i32 = 0o400000;
pub const O_CLOEXEC: i32 = 0o2000000;

// fcntl(2) commands.
pub const F_DUPFD: i32 = 0;
pub const F_GETFD: i32 = 1;
pub const F_SETFD: i32 = 2;
pub const F_GETFL: i32 = 3;
pub const F_SETFL: i32 = 4;
pub const F_DUPFD_CLOEXEC: i32 = 1030;
pub const FD_CLOEXEC: i32 = 1;

// flock(2) operations: a shared or an exclusive lock, release, and "do not wait".
pub const LOCK_SH: i32 = 1;
pub const LOCK_EX: i32 = 2;
pub const LOCK_NB: i32 = 4;
pub const LOCK_UN: i32 = 8;

pub const AT_FDCWD: Fd = -100;
pub const AT_SYMLINK_NOFOLLOW: i32 = 0x100;

// lseek(2) origins.
pub const SEEK_SET: i32 = 0;
pub const SEEK_CUR: i32 = 1;
pub const SEEK_END: i32 = 2;

/// memfd_create(2) flag: close the descriptor on `execve`.
pub const MFD_CLOEXEC: u32 = 1;

/// Opens `path`. `mode` is used only when `flags` contains `O_CREAT`.
pub fn open(path: &[u8], flags: i32, mode: u32) -> Result<Fd> {
    with_path(path, |p| {
        // SAFETY: `p` is a NUL-terminated path valid for the call.
        check(unsafe { syscall3(SYS_OPEN, p as usize, flags as usize, mode as usize) })
            .map(|fd| fd as Fd)
    })
}

/// Reads up to `buf.len()` bytes. Returns 0 at end of file.
pub fn read(fd: Fd, buf: &mut [u8]) -> Result<usize> {
    // SAFETY: the kernel writes at most buf.len() bytes into buf.
    check(unsafe { syscall3(SYS_READ, fd as usize, buf.as_mut_ptr() as usize, buf.len()) })
}

/// Writes up to `buf.len()` bytes and returns how many were written.
pub fn write(fd: Fd, buf: &[u8]) -> Result<usize> {
    // SAFETY: the kernel reads at most buf.len() bytes from buf.
    check(unsafe { syscall3(SYS_WRITE, fd as usize, buf.as_ptr() as usize, buf.len()) })
}

/// Writes all of `buf`, retrying short writes and `EINTR`. A write that makes no
/// progress without reporting an error fails with `EIO` instead of spinning.
pub fn write_all(fd: Fd, buf: &[u8]) -> Result<()> {
    let mut done = 0;
    while done < buf.len() {
        match write(fd, &buf[done..]) {
            Ok(0) => return Err(Errno::EIO),
            Ok(n) => done += n,
            Err(Errno::EINTR) => {}
            Err(error) => return Err(error),
        }
    }
    Ok(())
}

/// Closes `fd`. Linux releases the descriptor even when close reports `EINTR`, so it
/// is never retried (close(2)).
pub fn close(fd: Fd) -> Result<()> {
    // SAFETY: close takes one integer.
    check(unsafe { syscall1(SYS_CLOSE, fd as usize) }).map(|_| ())
}

/// Moves the file offset and returns the new offset from the start of the file.
pub fn lseek(fd: Fd, offset: i64, whence: i32) -> Result<i64> {
    // SAFETY: lseek takes three integers.
    check(unsafe { syscall3(SYS_LSEEK, fd as usize, offset as usize, whence as usize) })
        .map(|pos| pos as i64)
}

/// Makes `newfd` a copy of `oldfd`, closing `newfd` first if it was open.
pub fn dup2(oldfd: Fd, newfd: Fd) -> Result<Fd> {
    // SAFETY: dup2 takes two integers.
    check(unsafe { syscall2(SYS_DUP2, oldfd as usize, newfd as usize) }).map(|fd| fd as Fd)
}

/// Creates a pipe; returns `[read end, write end]`. `flags` may contain `O_CLOEXEC`
/// and `O_NONBLOCK`.
pub fn pipe2(flags: i32) -> Result<[Fd; 2]> {
    let mut fds: [Fd; 2] = [-1, -1];
    // SAFETY: the kernel writes two descriptors into `fds`.
    check(unsafe { syscall2(SYS_PIPE2, fds.as_mut_ptr() as usize, flags as usize) })?;
    Ok(fds)
}

/// Creates a pipe with no flags; returns `[read end, write end]`.
pub fn pipe() -> Result<[Fd; 2]> {
    pipe2(0)
}

/// `fcntl(2)` for the commands Slopinux uses, all of which take an integer argument
/// (ignored by `F_GETFD` and `F_GETFL`). Any other command fails with `EINVAL`.
pub fn fcntl(fd: Fd, cmd: i32, arg: i32) -> Result<i32> {
    match cmd {
        F_GETFD | F_GETFL | F_SETFD | F_SETFL | F_DUPFD | F_DUPFD_CLOEXEC => {}
        _ => return Err(Errno::EINVAL),
    }
    // SAFETY: every accepted command takes an integer argument.
    check(unsafe { syscall3(SYS_FCNTL, fd as usize, cmd as usize, arg as usize) })
        .map(|value| value as i32)
}

/// Takes or releases an advisory lock on the open file of `fd` (flock(2)). `operation`
/// is `LOCK_SH`, `LOCK_EX` or `LOCK_UN`, optionally with `LOCK_NB`; a lock held
/// elsewhere then fails with `EAGAIN` instead of waiting. Anything else fails with
/// `EINVAL`. A wait interrupted by a signal fails with `EINTR`.
pub fn flock(fd: Fd, operation: i32) -> Result<()> {
    match operation & !LOCK_NB {
        LOCK_SH | LOCK_EX | LOCK_UN => {}
        _ => return Err(Errno::EINVAL),
    }
    // SAFETY: flock takes two integers.
    check(unsafe { syscall2(SYS_FLOCK, fd as usize, operation as usize) }).map(|_| ())
}

/// Creates an anonymous memory file (memfd_create(2)). `name` is a debugging label.
pub fn memfd_create(name: &[u8], flags: u32) -> Result<Fd> {
    with_path(name, |p| {
        // SAFETY: `p` is a NUL-terminated name valid for the call.
        check(unsafe { syscall2(SYS_MEMFD_CREATE, p as usize, flags as usize) }).map(|fd| fd as Fd)
    })
}
