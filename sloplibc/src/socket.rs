//! Sockets (socket(2), unix(7); D-019). Slopinux uses Unix-domain sockets only so
//! far, so addresses are filesystem paths.

use core::mem::{offset_of, size_of};

use crate::arch::{
    syscall2, syscall3, syscall4, syscall6, SYS_ACCEPT, SYS_ACCEPT4, SYS_BIND, SYS_CONNECT,
    SYS_LISTEN, SYS_RECVFROM, SYS_SENDTO, SYS_SHUTDOWN, SYS_SOCKET, SYS_SOCKETPAIR,
};
use crate::errno::{check, Errno, Result};
use crate::fd::Fd;

// Address families and socket types.
pub const AF_UNIX: i32 = 1;
pub const AF_LOCAL: i32 = AF_UNIX;
pub const SOCK_STREAM: i32 = 1;
pub const SOCK_DGRAM: i32 = 2;
pub const SOCK_SEQPACKET: i32 = 5;
pub const SOCK_NONBLOCK: i32 = 0o4000;
pub const SOCK_CLOEXEC: i32 = 0o2000000;

pub const SHUT_RD: i32 = 0;
pub const SHUT_WR: i32 = 1;
pub const SHUT_RDWR: i32 = 2;

/// Do not raise SIGPIPE when the peer has closed.
pub const MSG_NOSIGNAL: i32 = 0x4000;

/// Size of `sun_path`, terminator included.
pub const UNIX_PATH_MAX: usize = 108;

/// Unix-domain socket address (unix(7)).
#[repr(C)]
struct SockaddrUn {
    sun_family: u16,
    sun_path: [u8; UNIX_PATH_MAX],
}

const _: () = assert!(size_of::<SockaddrUn>() == 110);
const _: () = assert!(offset_of!(SockaddrUn, sun_path) == 2);

/// Builds the address for `path` and its length, terminating NUL included. Fails
/// with `ENAMETOOLONG` if the path does not fit and with `EINVAL` if it is empty or
/// contains a NUL byte.
fn unix_address(path: &[u8]) -> Result<(SockaddrUn, usize)> {
    if path.is_empty() || path.contains(&0) {
        return Err(Errno::EINVAL);
    }
    if path.len() >= UNIX_PATH_MAX {
        return Err(Errno::ENAMETOOLONG);
    }
    let mut address = SockaddrUn { sun_family: AF_UNIX as u16, sun_path: [0; UNIX_PATH_MAX] };
    address.sun_path[..path.len()].copy_from_slice(path);
    Ok((address, offset_of!(SockaddrUn, sun_path) + path.len() + 1))
}

pub fn socket(domain: i32, kind: i32, protocol: i32) -> Result<Fd> {
    // SAFETY: socket takes three integers.
    check(unsafe { syscall3(SYS_SOCKET, domain as usize, kind as usize, protocol as usize) })
        .map(|fd| fd as Fd)
}

/// Creates a connected pair of sockets.
pub fn socketpair(domain: i32, kind: i32, protocol: i32) -> Result<[Fd; 2]> {
    let mut fds: [Fd; 2] = [-1, -1];
    // SAFETY: the kernel writes two descriptors into `fds`.
    check(unsafe {
        syscall4(
            SYS_SOCKETPAIR,
            domain as usize,
            kind as usize,
            protocol as usize,
            fds.as_mut_ptr() as usize,
        )
    })?;
    Ok(fds)
}

/// Binds a Unix-domain socket to the filesystem path `path`.
pub fn bind_unix(fd: Fd, path: &[u8]) -> Result<()> {
    let (address, len) = unix_address(path)?;
    // SAFETY: `address` is valid for `len` bytes.
    check(unsafe { syscall3(SYS_BIND, fd as usize, &address as *const SockaddrUn as usize, len) })
        .map(|_| ())
}

/// Connects a Unix-domain socket to the socket bound at `path`.
pub fn connect_unix(fd: Fd, path: &[u8]) -> Result<()> {
    let (address, len) = unix_address(path)?;
    // SAFETY: `address` is valid for `len` bytes.
    check(unsafe {
        syscall3(SYS_CONNECT, fd as usize, &address as *const SockaddrUn as usize, len)
    })
    .map(|_| ())
}

pub fn listen(fd: Fd, backlog: i32) -> Result<()> {
    // SAFETY: listen takes two integers.
    check(unsafe { syscall2(SYS_LISTEN, fd as usize, backlog as usize) }).map(|_| ())
}

/// Accepts a connection; the peer address is not returned.
pub fn accept(fd: Fd) -> Result<Fd> {
    // SAFETY: null address pointers tell the kernel not to store the peer address.
    check(unsafe { syscall3(SYS_ACCEPT, fd as usize, 0, 0) }).map(|fd| fd as Fd)
}

/// Accepts a connection with `SOCK_CLOEXEC` and/or `SOCK_NONBLOCK` applied to the
/// new descriptor.
pub fn accept4(fd: Fd, flags: i32) -> Result<Fd> {
    // SAFETY: null address pointers tell the kernel not to store the peer address.
    check(unsafe { syscall4(SYS_ACCEPT4, fd as usize, 0, 0, flags as usize) }).map(|fd| fd as Fd)
}

pub fn shutdown(fd: Fd, how: i32) -> Result<()> {
    // SAFETY: shutdown takes two integers.
    check(unsafe { syscall2(SYS_SHUTDOWN, fd as usize, how as usize) }).map(|_| ())
}

/// Sends `buf` on a connected socket. `MSG_NOSIGNAL` avoids SIGPIPE on a closed
/// peer.
pub fn send(fd: Fd, buf: &[u8], flags: i32) -> Result<usize> {
    // SAFETY: the kernel reads at most buf.len() bytes; no destination address.
    check(unsafe {
        syscall6(SYS_SENDTO, fd as usize, buf.as_ptr() as usize, buf.len(), flags as usize, 0, 0)
    })
}

/// Receives into `buf` from a connected socket. Returns 0 when the peer has closed.
pub fn recv(fd: Fd, buf: &mut [u8], flags: i32) -> Result<usize> {
    // SAFETY: the kernel writes at most buf.len() bytes; no source address.
    check(unsafe {
        syscall6(SYS_RECVFROM, fd as usize, buf.as_mut_ptr() as usize, buf.len(), flags as usize, 0, 0)
    })
}
