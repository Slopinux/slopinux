//! Descriptor faults on demand, compiled only into `slopsh-fault-test`
//! (`--cfg slop_fault_injection`), never into an image. The tests choose them
//! through the environment:
//!
//! - `SLOPSH_TEST_CLOSE_ERROR`: closing a descriptor of 10 or more reports EIO
//!   after it was closed (Linux releases the descriptor even when close fails).
//! - `SLOPSH_TEST_RESTORE_ERROR`: copying a descriptor of 10 or more onto
//!   standard error fails with EBADF, as restoring a saved stderr would.

use sloplibc::env;
use sloplibc::errno::Errno;
use sloplibc::fd::Fd;

pub fn close(fd: Fd, result: Result<(), Errno>) -> Result<(), Errno> {
    if fd >= 10 && result.is_ok() && env::is_set(b"SLOPSH_TEST_CLOSE_ERROR") {
        return Err(Errno::EIO);
    }
    result
}

/// The error to report instead of copying `from` onto `to`, if any.
pub fn dup(from: Fd, to: Fd) -> Option<Errno> {
    if from >= 10 && to == 2 && env::is_set(b"SLOPSH_TEST_RESTORE_ERROR") {
        return Some(Errno::EBADF);
    }
    None
}
