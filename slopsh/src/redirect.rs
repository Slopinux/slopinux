//! Redirections: applying one to a descriptor, and saving and restoring the
//! descriptors a builtin or compound command redirects in the shell itself.

use alloc::boxed::Box;
use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_DUPFD_CLOEXEC, F_GETFD, F_GETFL, F_SETFD, MFD_CLOEXEC, O_ACCMODE, O_APPEND, O_CLOEXEC, O_CREAT, O_EXCL, O_RDONLY, O_TRUNC, O_WRONLY, SEEK_SET};
use sloplibc::fs;

use crate::ast::{Redirect, RedirectOp};
use crate::process::{close_fd, close_reporting, dup_fd, move_fd};
use crate::shell::{decimal, FD_MAX, OPT_NOCLOBBER};
use crate::{err_raw, parse, say};

const UNCHANGED: Fd = -2;
const CLOSED: Fd = -1;

#[derive(Clone, Copy)]
pub struct SavedFd {
    backup: Fd,
    flags: i32,
}

/// Saved descriptors 0 to `FD_MAX`.
pub type SavedFds = Box<[SavedFd; FD_MAX as usize + 1]>;

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Restore {
    Restored,
    CleanupError,
    StandardLost,
}

fn close_backups(saved: &SavedFds) {
    for slot in saved.iter() {
        if slot.backup >= 0 {
            let _ = close_reporting(slot.backup);
        }
    }
}

/// Saves each descriptor `redirects` will change, above `FD_MAX`.
pub fn save(redirects: &[Redirect]) -> Result<SavedFds, ()> {
    let mut saved: SavedFds = Box::new([SavedFd { backup: UNCHANGED, flags: 0 }; FD_MAX as usize + 1]);
    for redirect in redirects {
        let slot = &mut saved[redirect.fd as usize];
        if slot.backup != UNCHANGED {
            continue;
        }
        let failure = match fd::fcntl(redirect.fd, F_GETFD, 0) {
            Err(Errno::EBADF) => {
                slot.backup = CLOSED;
                continue;
            }
            Err(error) => error,
            Ok(flags) => match fd::fcntl(redirect.fd, F_DUPFD_CLOEXEC, FD_MAX + 1) {
                Ok(backup) => {
                    *slot = SavedFd { backup, flags };
                    continue;
                }
                Err(error) => error,
            },
        };
        say!(b"save redirected descriptors: ", failure);
        close_backups(&saved);
        return Err(());
    }
    Ok(saved)
}

/// Writes the message to `diagnostic_fd` (the saved stderr while fd 2 is not
/// restored yet).
fn report_restore_error(diagnostic_fd: Fd, fd: Fd, error: Errno, fatal: bool) {
    let mut message = Vec::new();
    if fatal {
        message.extend_from_slice(b"slopsh: cannot restore standard fd ");
    } else {
        message.extend_from_slice(b"slopsh: restore fd ");
    }
    message.extend_from_slice(&decimal(i64::from(fd)));
    message.extend_from_slice(if fatal { b"; exiting: " } else { b": " });
    crate::diag::Part::add(&error, &mut message);
    message.push(b'\n');
    let _ = fd::write_all(diagnostic_fd, &message);
}

/// Keeps the new descriptors: only the backups are closed.
pub fn discard(saved: &SavedFds) {
    close_backups(saved);
}

/// Puts the saved descriptors back.
pub fn restore(saved: &SavedFds) -> Restore {
    let mut result = Restore::Restored;
    let diagnostic_fd = if saved[2].backup >= 0 { saved[2].backup } else { 2 };
    for (fd, slot) in saved.iter().enumerate() {
        let fd = fd as Fd;
        if slot.backup == CLOSED {
            if let Err(error) = close_fd(fd) {
                if error != Errno::EBADF {
                    // On Linux a close error still releases the descriptor.
                    report_restore_error(diagnostic_fd, fd, error, false);
                    if result == Restore::Restored {
                        result = Restore::CleanupError;
                    }
                }
            }
        } else if slot.backup >= 0 {
            let restored = dup_fd(slot.backup, fd).and_then(|_| fd::fcntl(fd, F_SETFD, slot.flags));
            if let Err(error) = restored {
                report_restore_error(diagnostic_fd, fd, error, fd <= 2);
                if fd <= 2 {
                    result = Restore::StandardLost;
                } else if result == Restore::Restored {
                    result = Restore::CleanupError;
                }
            }
        }
    }
    for slot in saved.iter() {
        if slot.backup >= 0 && close_reporting(slot.backup).is_err() && result == Restore::Restored {
            result = Restore::CleanupError;
        }
    }
    result
}

fn redirect_dup(redirect: &Redirect, operand: &[u8]) -> Result<(), Errno> {
    if operand == b"-" {
        return match close_fd(redirect.fd) {
            Ok(()) | Err(Errno::EBADF) => Ok(()),
            Err(error) => Err(error),
        };
    }
    let source = parse::fd_number(operand).ok_or(Errno::EINVAL)?;
    let flags = fd::fcntl(source, F_GETFL, 0)?;
    let unusable = if redirect.op == RedirectOp::DupIn { O_WRONLY } else { O_RDONLY };
    if flags & O_ACCMODE == unusable {
        return Err(Errno::EBADF);
    }
    dup_fd(source, redirect.fd).map(|_| ())
}

/// `>` with `set -C` (XCU 2.7.2): fails if the file exists and is a regular file. A
/// new file is created exclusively; an existing one is opened without truncation
/// and accepted only if it is not a regular file (a device such as /dev/null).
fn open_noclobber(operand: &[u8]) -> Result<Fd, Errno> {
    match fd::open(operand, O_CLOEXEC | O_WRONLY | O_CREAT | O_EXCL, 0o666) {
        Err(Errno::EEXIST) => {}
        other => return other,
    }
    let file = fd::open(operand, O_CLOEXEC | O_WRONLY, 0)?;
    let error = match fs::fstat(file) {
        Err(error) => Some(error),
        Ok(info) if info.is_file() => Some(Errno::EEXIST),
        Ok(_) => None,
    };
    if let Some(error) = error {
        let _ = close_reporting(file);
        return Err(error);
    }
    Ok(file)
}

fn redirect_file(redirect: &Redirect, operand: &[u8], noclobber: bool) -> Result<(), Errno> {
    let mut flags = O_CLOEXEC | O_RDONLY;
    if redirect.op != RedirectOp::Read {
        flags = O_CLOEXEC | O_WRONLY | O_CREAT | if redirect.op == RedirectOp::Append { O_APPEND } else { O_TRUNC };
    }
    // As with standard Unix shells, new output files are subject to the umask.
    let file = if redirect.op == RedirectOp::Write && noclobber {
        open_noclobber(operand)?
    } else {
        fd::open(operand, flags, 0o666)?
    };
    let result = dup_fd(file, redirect.fd);
    if file != redirect.fd || result.is_err() {
        if let Err(error) = close_reporting(file) {
            if result.is_ok() {
                return Err(error);
            }
        }
    }
    result.map(|_| ())
}

/// The body goes into an anonymous memory file: no helper process, no pipe capacity
/// limit, and the reader can seek like a regular file.
fn redirect_heredoc(redirect: &Redirect, body: &[u8]) -> Result<(), Errno> {
    let memory = fd::memfd_create(b"slopsh-here-document", MFD_CLOEXEC)?;
    let memory = move_fd(memory, FD_MAX + 1)?;
    if let Err(error) = fd::write_all(memory, body) {
        let _ = close_reporting(memory);
        return Err(error);
    }
    let result = fd::lseek(memory, 0, SEEK_SET).and_then(|_| dup_fd(memory, redirect.fd));
    if let Err(error) = close_reporting(memory) {
        if result.is_ok() {
            return Err(error);
        }
    }
    result.map(|_| ())
}

/// Applies one redirection; `operand` is its expanded word, or the expanded body of
/// a here-document. Reports a failure.
pub fn apply(redirect: &Redirect, operand: &[u8], options: u32) -> Result<(), ()> {
    let result = match redirect.op {
        RedirectOp::Heredoc => redirect_heredoc(redirect, operand),
        RedirectOp::DupIn | RedirectOp::DupOut => redirect_dup(redirect, operand),
        _ => redirect_file(redirect, operand, options & OPT_NOCLOBBER != 0),
    };
    match result {
        Ok(()) => Ok(()),
        Err(error) => {
            let shown: &[u8] = if redirect.op == RedirectOp::Heredoc { b"here-document" } else { operand };
            err_raw!(b"slopsh: redirect fd ", redirect.fd, b" (", shown, b"): ", error, b"\n");
            Err(())
        }
    }
}
