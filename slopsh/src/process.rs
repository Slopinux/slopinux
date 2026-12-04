//! Programs and descriptors: PATH search and `execve`, waiting for a child, and the
//! descriptor primitives every other part uses. `close` and `dup` go through
//! [`close_fd`] and [`dup_fd`], the only places the fault-injection build hooks.

use alloc::vec::Vec;

use sloplibc::cstr::CStringArray;
use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_DUPFD_CLOEXEC, F_SETFD, O_CLOEXEC};
use sloplibc::fs;
use sloplibc::process::{self, Pid};

use crate::say;
use crate::shell::{find, Shell};
use crate::signals;

/// Linux pathname limit, including the terminating NUL.
const PATH_BYTES: usize = 4096;

fn missing(error: Errno) -> bool {
    error == Errno::ENOENT || error == Errno::ENOTDIR
}

/// `close(2)`, the hook point for `SLOPSH_TEST_CLOSE_ERROR`.
pub fn close_fd(fd: Fd) -> Result<(), Errno> {
    let result = fd::close(fd);
    #[cfg(slop_fault_injection)]
    let result = crate::faults::close(fd, result);
    result
}

/// Makes `to` a copy of `from` (or clears close-on-exec when they are the same),
/// the hook point for `SLOPSH_TEST_RESTORE_ERROR`.
pub fn dup_fd(from: Fd, to: Fd) -> Result<Fd, Errno> {
    #[cfg(slop_fault_injection)]
    if let Some(error) = crate::faults::dup(from, to) {
        return Err(error);
    }
    loop {
        let result = if from == to {
            fd::fcntl(from, F_SETFD, 0).map(|_| to)
        } else {
            fd::dup2(from, to)
        };
        match result {
            Err(Errno::EINTR) => continue,
            other => return other,
        }
    }
}

/// Closes `fd`, reporting a failure.
pub fn close_reporting(fd: Fd) -> Result<(), Errno> {
    match close_fd(fd) {
        Ok(()) => Ok(()),
        Err(error) => {
            say!(b"close ", fd, b": ", error);
            Err(error)
        }
    }
}

/// Moves `fd` to the lowest free descriptor at or above `minimum`, with
/// close-on-exec. Takes ownership of `fd`, including on failure.
pub fn move_fd(fd: Fd, minimum: Fd) -> Result<Fd, Errno> {
    if fd >= minimum {
        return Ok(fd);
    }
    let moved = fd::fcntl(fd, F_DUPFD_CLOEXEC, minimum);
    match close_reporting(fd) {
        Err(error) => {
            if let Ok(moved) = moved {
                let _ = close_reporting(moved);
                return Err(error);
            }
            moved
        }
        Ok(()) => moved,
    }
}

/// A close-on-exec pipe whose ends are both above the standard descriptors.
pub fn pipe() -> Result<[Fd; 2], Errno> {
    let [read, write] = fd::pipe2(O_CLOEXEC)?;
    let read = match move_fd(read, 3) {
        Ok(fd) => fd,
        Err(error) => {
            let _ = close_reporting(write);
            return Err(error);
        }
    };
    let write = match move_fd(write, 3) {
        Ok(fd) => fd,
        Err(error) => {
            let _ = close_reporting(read);
            return Err(error);
        }
    };
    Ok([read, write])
}

/// The components of a PATH value; an empty one is the current directory.
fn components(path: &[u8]) -> impl Iterator<Item = &[u8]> {
    path.split(|&byte| byte == b':')
}

/// `directory/name`, or `name` for an empty directory; `None` past the pathname
/// limit.
fn join(directory: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    let prefix = directory.len() + usize::from(!directory.is_empty());
    if prefix >= PATH_BYTES || name.len() >= PATH_BYTES - prefix {
        return None;
    }
    let mut file = Vec::with_capacity(prefix + name.len());
    if !directory.is_empty() {
        file.extend_from_slice(directory);
        file.push(b'/');
    }
    file.extend_from_slice(name);
    Some(file)
}

/// Runs the program `argv[0]`, searching `path` unless the name has a slash.
/// Returns the error of the attempt that decides the outcome.
fn exec_command(shell: &mut Shell, argv: &[Vec<u8>], path: &[u8]) -> Errno {
    let mut array = CStringArray::new();
    for argument in argv {
        if let Err(error) = array.push(argument) {
            return error;
        }
    }
    signals::exec_mask(shell); // the command gets the startup signal mask
    let name = &argv[0];
    if find(name, b'/').is_some() {
        return process::execv(name, &array);
    }
    let mut saved = Errno::ENOENT;
    for directory in components(path) {
        match join(directory, name) {
            None => {
                if saved == Errno::ENOENT {
                    saved = Errno::ENAMETOOLONG;
                }
            }
            Some(file) => {
                let error = process::execv(&file, &array);
                if error == Errno::EACCES {
                    saved = error;
                } else if !missing(error) {
                    return error;
                }
            }
        }
    }
    saved
}

fn usable(file: &[u8], mode: i32) -> bool {
    fs::stat(file).is_ok_and(|status| status.is_file()) && fs::access(file, mode).is_ok()
}

/// With `X_OK`, finds what [`exec`] would run for `name`; with `R_OK`, the file `.`
/// reads.
pub fn find_file(name: &[u8], path: &[u8], mode: i32) -> Option<Vec<u8>> {
    if find(name, b'/').is_some() {
        if name.len() >= PATH_BYTES || !usable(name, mode) {
            return None;
        }
        return Some(name.to_vec());
    }
    components(path).filter_map(|directory| join(directory, name)).find(|file| usable(file, mode))
}

/// Replaces the process with the program; returns the exit status for the failure
/// (126 or 127) after reporting it.
pub fn exec(shell: &mut Shell, argv: &[Vec<u8>], path: &[u8]) -> i32 {
    if argv[0].is_empty() {
        say!(b"empty command name");
        return 127;
    }
    let error = exec_command(shell, argv, path);
    say!(argv[0], b": ", error);
    if missing(error) {
        127
    } else {
        126
    }
}

/// Waits for one child; its exit status, or 128 + the signal that ended it.
pub fn wait(pid: Pid) -> i32 {
    loop {
        match process::waitpid(pid, 0) {
            Err(Errno::EINTR) => continue,
            Err(error) => {
                say!(b"waitpid: ", error);
                return 1;
            }
            Ok((_, status)) => {
                return if status.exited() {
                    status.exit_status()
                } else {
                    128 + status.term_signal()
                };
            }
        }
    }
}
