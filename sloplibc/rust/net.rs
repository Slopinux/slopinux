//! Declarations of the C sloplibc network, poll and clock functions (D-065, D-092).
//!
//! Written by hand from `sys/socket.h`, `netinet/in.h`, `poll.h`, `time.h`,
//! `unistd.h` and `slopresolv.h`; keep each one identical to its header. They are a
//! separate module so that SPAM's HTTP client (Stage 8 #10) can use them without
//! growing `ffi`. POSIX-style functions return -1 and set `errno` ([`crate::ffi::errno`]).

#![allow(non_camel_case_types)]

use crate::ffi::{c_char, c_int, c_uint, c_void, size_t, ssize_t, Timespec};

pub type socklen_t = c_uint;
pub use crate::ffi::off_t;
pub type clockid_t = c_int;

// errno.h (x86_64 Linux numbers, D-062).
pub const EPIPE: c_int = 32;
pub const EINVAL: c_int = 22;
pub const ENOSPC: c_int = 28;
pub const EAFNOSUPPORT: c_int = 97;
pub const EMFILE: c_int = 24;
pub const EPROTONOSUPPORT: c_int = 93;
pub const ENOBUFS: c_int = 105;
pub const ECONNRESET: c_int = 104;
pub const ETIMEDOUT: c_int = 110;
pub const ECONNREFUSED: c_int = 111;
pub const EINPROGRESS: c_int = 115;

// sys/socket.h
pub const AF_UNSPEC: c_int = 0;
pub const AF_INET: c_int = 2;
pub const AF_INET6: c_int = 10;
pub const SOCK_STREAM: c_int = 1;
pub const SOCK_NONBLOCK: c_int = 0o4000;
pub const SOCK_CLOEXEC: c_int = 0o2000000;
pub const SOL_SOCKET: c_int = 1;
pub const SO_ERROR: c_int = 4;
pub const MSG_DONTWAIT: c_int = 0x40;
pub const MSG_NOSIGNAL: c_int = 0x4000;
// netinet/in.h
pub const IPPROTO_TCP: c_int = 6;
// poll.h
pub const POLLIN: i16 = 0x001;
pub const POLLOUT: i16 = 0x004;
pub const POLLERR: i16 = 0x008;
pub const POLLHUP: i16 = 0x010;
pub const POLLNVAL: i16 = 0x020;
// time.h
pub const CLOCK_REALTIME: clockid_t = 0;
pub const CLOCK_MONOTONIC: clockid_t = 1;
// unistd.h
pub const SEEK_SET: c_int = 0;

/// `struct sockaddr_in` (netinet/in.h). Port and address in network byte order.
/// The byte array preserves network order but lacks C's `in_addr_t` alignment.
#[repr(C, align(4))]
#[derive(Clone, Copy, Debug)]
pub struct SockaddrIn {
    pub sin_family: u16,
    pub sin_port: u16,
    pub sin_addr: [u8; 4],
    pub sin_zero: [u8; 8],
}

/// `struct sockaddr_in6` (netinet/in.h).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SockaddrIn6 {
    pub sin6_family: u16,
    pub sin6_port: u16,
    pub sin6_flowinfo: u32,
    pub sin6_addr: [u8; 16],
    pub sin6_scope_id: u32,
}

#[repr(C)]
#[derive(Default)]
pub struct AddrInfo {
    pub ai_flags: c_int,
    pub ai_family: c_int,
    pub ai_socktype: c_int,
    pub ai_protocol: c_int,
    pub ai_addrlen: socklen_t,
    pub ai_addr: *mut c_void,
    pub ai_canonname: *mut c_char,
    pub ai_next: *mut AddrInfo,
}

pub const EAI_SYSTEM: c_int = -11;

/// `struct pollfd` (poll.h).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Pollfd {
    pub fd: c_int,
    pub events: i16,
    pub revents: i16,
}

/// `struct slop_addr` (slopresolv.h): an IPv4 (4 bytes used) or IPv6 address.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct SlopAddr {
    pub family: c_int,
    pub bytes: [u8; 16],
}

/// `struct slop_resolve_config` (slopresolv.h); null paths and port 0 take defaults.
#[repr(C)]
pub struct SlopResolveConfig {
    pub hosts_path: *const c_char,
    pub resolv_path: *const c_char,
    pub port: c_uint,
}

pub const SLOP_RESOLVE_NAME_MAX: usize = 254;

/// `struct slop_resolve_result` (slopresolv.h).
#[repr(C)]
pub struct SlopResolveResult {
    pub count: size_t,
    pub canonical: [c_char; SLOP_RESOLVE_NAME_MAX],
    pub error: c_int,
}

/// `struct slop_resolve_buffer` (slopresolv.h): room for the largest DNS reply.
/// Callers allocate it on the heap (docs/spam/README.md, D-074).
#[repr(C)]
pub struct SlopResolveBuffer {
    pub message: [u8; 65535],
}

/// `enum slop_resolve_status` values (slopresolv.h).
pub const SLOP_RESOLVE_FOUND: c_int = 0;
pub const SLOP_RESOLVE_NO_NAME: c_int = 1;
pub const SLOP_RESOLVE_NO_DATA: c_int = 2;
pub const SLOP_RESOLVE_SERVER_FAILURE: c_int = 3;
pub const SLOP_RESOLVE_NO_REPLY: c_int = 4;
pub const SLOP_RESOLVE_NO_SERVERS: c_int = 5;
pub const SLOP_RESOLVE_BAD_NAME: c_int = 6;
pub const SLOP_RESOLVE_LOCAL_ERROR: c_int = 7;

extern "C" {
    pub fn getaddrinfo(
        node: *const c_char, service: *const c_char, hints: *const AddrInfo,
        result: *mut *mut AddrInfo,
    ) -> c_int;
    pub fn freeaddrinfo(list: *mut AddrInfo);
    pub fn gai_strerror(error: c_int) -> *const c_char;
    // sys/socket.h
    pub fn socket(domain: c_int, kind: c_int, protocol: c_int) -> c_int;
    pub fn connect(fd: c_int, addr: *const c_void, len: socklen_t) -> c_int;
    pub fn getsockopt(
        fd: c_int,
        level: c_int,
        name: c_int,
        value: *mut c_void,
        len: *mut socklen_t,
    ) -> c_int;
    pub fn send(fd: c_int, buf: *const c_void, len: size_t, flags: c_int) -> ssize_t;
    pub fn recv(fd: c_int, buf: *mut c_void, len: size_t, flags: c_int) -> ssize_t;
    // Used by test programs that run a loopback server (Stage 8 #13 part 5).
    pub fn bind(fd: c_int, addr: *const c_void, len: socklen_t) -> c_int;
    pub fn listen(fd: c_int, backlog: c_int) -> c_int;
    pub fn accept4(fd: c_int, addr: *mut c_void, len: *mut socklen_t, flags: c_int) -> c_int;
    pub fn getsockname(fd: c_int, addr: *mut c_void, len: *mut socklen_t) -> c_int;

    // poll.h (nfds_t is unsigned long)
    pub fn poll(fds: *mut Pollfd, nfds: u64, timeout: c_int) -> c_int;

    // time.h
    pub fn clock_gettime(clock: clockid_t, tp: *mut Timespec) -> c_int;

    // unistd.h
    pub fn lseek(fd: c_int, offset: off_t, whence: c_int) -> off_t;
    pub fn ftruncate(fd: c_int, length: off_t) -> c_int;

    // slopresolv.h: returns an `enum slop_resolve_status` (an int).
    pub fn slop_resolve(
        config: *const SlopResolveConfig,
        name: *const c_char,
        family: c_int,
        timeout_ms: c_int,
        addrs: *mut SlopAddr,
        max: size_t,
        result: *mut SlopResolveResult,
        buffer: *mut SlopResolveBuffer,
    ) -> c_int;
    pub fn slop_resolve_text(status: c_int) -> *const c_char;
}

const _: () = assert!(core::mem::size_of::<SockaddrIn>() == 16);
const _: () = assert!(core::mem::size_of::<SockaddrIn6>() == 28);
const _: () = assert!(core::mem::size_of::<Pollfd>() == 8);
const _: () = assert!(core::mem::size_of::<SlopAddr>() == 20);
const _: () = assert!(core::mem::size_of::<SlopResolveConfig>() == 24);
const _: () = assert!(core::mem::offset_of!(SlopResolveResult, error) == 264);
