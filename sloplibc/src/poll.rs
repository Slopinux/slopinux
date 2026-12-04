//! `poll(2)`: wait for events on a set of file descriptors (D-019).

use core::mem::size_of;

use crate::arch::{syscall3, SYS_POLL};
use crate::errno::{check, Result};
use crate::fd::Fd;

pub const POLLIN: i16 = 0x001;
pub const POLLPRI: i16 = 0x002;
pub const POLLOUT: i16 = 0x004;
pub const POLLERR: i16 = 0x008;
pub const POLLHUP: i16 = 0x010;
pub const POLLNVAL: i16 = 0x020;

/// The kernel's `struct pollfd`.
#[repr(C)]
#[derive(Copy, Clone, Debug, Default, PartialEq, Eq)]
pub struct PollFd {
    pub fd: Fd,
    /// Events to wait for.
    pub events: i16,
    /// Events that occurred, filled in by [`poll`].
    pub revents: i16,
}

const _: () = assert!(size_of::<PollFd>() == 8);

impl PollFd {
    pub const fn new(fd: Fd, events: i16) -> PollFd {
        PollFd { fd, events, revents: 0 }
    }
}

/// Waits until one of `fds` is ready or `timeout_ms` milliseconds pass (-1: wait
/// forever). Returns the number of entries with non-zero `revents`; 0 means the
/// timeout expired.
pub fn poll(fds: &mut [PollFd], timeout_ms: i32) -> Result<usize> {
    // SAFETY: the kernel reads and writes fds.len() pollfd structures.
    check(unsafe { syscall3(SYS_POLL, fds.as_mut_ptr() as usize, fds.len(), timeout_ms as usize) })
}
