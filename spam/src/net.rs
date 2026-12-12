//! Socket, clock and name-resolution helpers for the HTTP client (Stage 8 #10, D-092).
//!
//! Names are resolved with sloplibc's `slop_resolve` (slopresolv.h, D-074), whose
//! 64 KiB working buffer is allocated once on the heap. Connections are opened with
//! sloplibc's `socket`/`connect` on non-blocking sockets, so the scheduler can wait for
//! many of them with one `poll`.

use alloc::boxed::Box;
use alloc::ffi::CString;
use alloc::vec::Vec;
use core::mem::size_of;

use sloplibc::ffi::{self, c_int, Timespec};
use sloplibc::net::{self as c, SlopAddr, SlopResolveBuffer, SlopResolveConfig, SlopResolveResult};

use crate::fs::Fd;

/// The most addresses taken from one lookup.
pub const MAX_ADDRESSES: usize = 16;

/// ENFILE (the system's file table is full). Linux's number; sloplibc's errno.h does
/// not list it, but `socket` can report it.
pub const ENFILE: i32 = 23;

/// Whether a failed `socket()` is a local failure that no other address or mirror can
/// avoid: descriptor or memory exhaustion. Anything else (for example EAFNOSUPPORT on
/// a kernel without IPv6) fails only that address, as in sloplibc's
/// `slop_tcp_connect`.
pub fn socket_error_is_local(errno: i32) -> bool {
    matches!(errno, c::EMFILE | ENFILE | c::ENOBUFS | ffi::ENOMEM)
}

/// Milliseconds of the monotonic clock, or the errno of a failed `clock_gettime`.
pub fn now_ms() -> Result<u64, i32> {
    let mut ts = Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: `ts` is a valid, writable `struct timespec`.
    if unsafe { c::clock_gettime(c::CLOCK_MONOTONIC, &mut ts) } != 0 {
        return Err(ffi::errno());
    }
    let sec = u64::try_from(ts.tv_sec).unwrap_or(0);
    let msec = u64::try_from(ts.tv_nsec).unwrap_or(0) / 1_000_000;
    Ok(sec.saturating_mul(1000).saturating_add(msec))
}

/// Seconds since 1970-01-01T00:00:00Z from the real-time clock, for certificate
/// validity (D-119), or the errno of a failed `clock_gettime`.
pub fn unix_time() -> Result<i64, i32> {
    let mut ts = Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: `ts` is a valid, writable `struct timespec`.
    if unsafe { c::clock_gettime(c::CLOCK_REALTIME, &mut ts) } != 0 {
        return Err(ffi::errno());
    }
    Ok(ts.tv_sec)
}

/// Why a lookup failed: the `enum slop_resolve_status` value and, for a local
/// error, its errno. A local error (an unusable hosts file or resolv.conf) is not
/// the mirror's fault; see [`ResolveFailure::is_local`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ResolveFailure {
    pub status: i32,
    pub errno: i32,
}

impl ResolveFailure {
    /// `SLOP_RESOLVE_LOCAL_ERROR`: this machine's resolver files or resources.
    pub fn is_local(self) -> bool {
        self.status == c::SLOP_RESOLVE_LOCAL_ERROR
    }

    /// The same texts as `slop_resolve_text`.
    pub fn text(self) -> &'static str {
        match self.status {
            c::SLOP_RESOLVE_NO_NAME => "no such name",
            c::SLOP_RESOLVE_NO_DATA => "no address for the name",
            c::SLOP_RESOLVE_SERVER_FAILURE => "name server failure",
            c::SLOP_RESOLVE_NO_REPLY => "no reply from the name servers",
            c::SLOP_RESOLVE_NO_SERVERS => "no name servers configured",
            c::SLOP_RESOLVE_BAD_NAME => "invalid host name",
            _ => "local error during name resolution",
        }
    }
}

/// Resolver configuration and the heap-allocated working buffer.
pub struct Resolver {
    buffer: Box<SlopResolveBuffer>,
    hosts: Option<CString>,
    resolv: Option<CString>,
    port: u16,
    /// No lookup waits past this time on the monotonic clock (`now_ms`); see
    /// [`Resolver::cap_at`].
    cap: Option<u64>,
}

impl Resolver {
    /// `hosts`/`resolv`: files to use instead of /etc/hosts and /etc/resolv.conf
    /// (slopresolv.h applies its ownership rules to them); `port`: the nameservers'
    /// port, 0 for 53.
    pub fn new(hosts: Option<CString>, resolv: Option<CString>, port: u16) -> Resolver {
        // SAFETY: an all-zero byte array is a valid `SlopResolveBuffer`.
        let buffer = unsafe { Box::<SlopResolveBuffer>::new_zeroed().assume_init() };
        Resolver { buffer, hosts, resolv, port, cap: None }
    }

    /// Cuts every later lookup short at `deadline` (`None`: no cap): the download
    /// scheduler sets it to the earliest overall limit of the running downloads,
    /// so that no file runs over its limit while a lookup blocks them all
    /// (owners' answer 192.b, D-118). A lookup cut this way fails as unanswered;
    /// numeric addresses and hosts-file names are found at once regardless.
    pub fn cap_at(&mut self, deadline: Option<u64>) {
        self.cap = deadline;
    }

    /// Up to [`MAX_ADDRESSES`] addresses of `host` (IPv4 before IPv6 from DNS), in
    /// at most `timeout_ms` (above 0) and never past the cap ([`Resolver::cap_at`]).
    pub fn resolve(&mut self, host: &str, timeout_ms: i32) -> Result<Vec<SlopAddr>, ResolveFailure> {
        let local = |errno| ResolveFailure { status: c::SLOP_RESOLVE_LOCAL_ERROR, errno };
        let timeout_ms = match self.cap {
            Some(cap) => {
                let left = cap.saturating_sub(now_ms().map_err(local)?);
                timeout_ms.min(i32::try_from(left).unwrap_or(i32::MAX))
            }
            None => timeout_ms,
        };
        let name = CString::new(host).map_err(|_| local(c::EINVAL))?;
        let config = SlopResolveConfig {
            hosts_path: self.hosts.as_ref().map_or(core::ptr::null(), |p| p.as_ptr()),
            resolv_path: self.resolv.as_ref().map_or(core::ptr::null(), |p| p.as_ptr()),
            port: u32::from(self.port),
        };
        let mut addrs = [SlopAddr { family: 0, bytes: [0; 16] }; MAX_ADDRESSES];
        let mut result = SlopResolveResult { count: 0, canonical: [0; c::SLOP_RESOLVE_NAME_MAX], error: 0 };
        // SAFETY: every pointer is valid for the call: the config and its optional
        // NUL-terminated paths, the NUL-terminated name, `addrs` with room for
        // MAX_ADDRESSES entries, `result`, and the 65,535-byte buffer.
        let status = unsafe {
            c::slop_resolve(
                &config,
                name.as_ptr(),
                c::AF_UNSPEC,
                timeout_ms.max(1),
                addrs.as_mut_ptr(),
                MAX_ADDRESSES,
                &mut result,
                &mut *self.buffer,
            )
        };
        if status != c::SLOP_RESOLVE_FOUND || result.count == 0 {
            let status = if status == c::SLOP_RESOLVE_FOUND { c::SLOP_RESOLVE_NO_DATA } else { status };
            return Err(ResolveFailure { status, errno: result.error });
        }
        Ok(addrs[..result.count.min(MAX_ADDRESSES)].to_vec())
    }
}

/// How a non-blocking connect started.
pub enum Connecting {
    /// Connected at once (common on loopback).
    Connected(Fd),
    /// In progress: wait for POLLOUT, then call [`connect_result`].
    InProgress(Fd),
}

/// Opens a non-blocking, close-on-exec TCP socket and starts connecting it to
/// `addr`:`port`. An error is `(local, errno)`: `local` is true only for a `socket`
/// failure that [`socket_error_is_local`] calls local; other `socket` and all
/// `connect` failures concern this address only.
pub fn connect_start(addr: &SlopAddr, port: u16) -> Result<Connecting, (bool, i32)> {
    // SAFETY: socket takes plain integers.
    let fd = unsafe {
        c::socket(addr.family, c::SOCK_STREAM | c::SOCK_NONBLOCK | c::SOCK_CLOEXEC, c::IPPROTO_TCP)
    };
    if fd < 0 {
        let errno = ffi::errno();
        return Err((socket_error_is_local(errno), errno));
    }
    let fd = Fd(fd);
    let status = match addr.family {
        c::AF_INET => {
            let mut v4 = [0u8; 4];
            v4.copy_from_slice(&addr.bytes[..4]);
            let sa = c::SockaddrIn {
                sin_family: c::AF_INET as u16,
                sin_port: port.to_be(),
                sin_addr: v4,
                sin_zero: [0; 8],
            };
            // SAFETY: `sa` is a complete sockaddr_in and its size is passed.
            unsafe { c::connect(fd.0, (&sa as *const c::SockaddrIn).cast(), size_of::<c::SockaddrIn>() as u32) }
        }
        c::AF_INET6 => {
            let sa = c::SockaddrIn6 {
                sin6_family: c::AF_INET6 as u16,
                sin6_port: port.to_be(),
                sin6_flowinfo: 0,
                sin6_addr: addr.bytes,
                sin6_scope_id: 0,
            };
            // SAFETY: `sa` is a complete sockaddr_in6 and its size is passed.
            unsafe { c::connect(fd.0, (&sa as *const c::SockaddrIn6).cast(), size_of::<c::SockaddrIn6>() as u32) }
        }
        _ => return Err((false, c::EAFNOSUPPORT)),
    };
    if status == 0 {
        return Ok(Connecting::Connected(fd));
    }
    let errno = ffi::errno();
    // A non-blocking connect interrupted by a signal still goes on (connect(2)).
    if errno == c::EINPROGRESS || errno == ffi::EINTR {
        return Ok(Connecting::InProgress(fd));
    }
    Err((false, errno))
}

/// The result of a connect that [`connect_start`] left in progress, after POLLOUT:
/// 0 when connected, else the errno.
pub fn connect_result(fd: &Fd) -> i32 {
    let mut error: c_int = 0;
    let mut len = size_of::<c_int>() as u32;
    // SAFETY: `error` and `len` are valid and writable for an int-sized option.
    let status = unsafe {
        c::getsockopt(fd.0, c::SOL_SOCKET, c::SO_ERROR, (&mut error as *mut c_int).cast(), &mut len)
    };
    if status != 0 {
        return ffi::errno();
    }
    error
}

/// `send` without blocking or SIGPIPE: bytes sent, `Ok(0)` if it would block (or
/// `bytes` is empty), or the errno.
pub fn send(fd: &Fd, bytes: &[u8]) -> Result<usize, i32> {
    // SAFETY: `bytes` is valid for reading for its whole length.
    let n = unsafe { c::send(fd.0, bytes.as_ptr().cast(), bytes.len(), c::MSG_NOSIGNAL | c::MSG_DONTWAIT) };
    if n < 0 {
        let errno = ffi::errno();
        return if errno == ffi::EAGAIN || errno == ffi::EINTR { Ok(0) } else { Err(errno) };
    }
    Ok(usize::try_from(n).unwrap_or(0).min(bytes.len()))
}

/// `recv` without blocking: `Some(n)` bytes (0 at the end of the stream), `None` if it
/// would block, or the errno.
pub fn recv(fd: &Fd, buffer: &mut [u8]) -> Result<Option<usize>, i32> {
    // SAFETY: `buffer` is valid for writing for its whole length.
    let n = unsafe { c::recv(fd.0, buffer.as_mut_ptr().cast(), buffer.len(), c::MSG_DONTWAIT) };
    if n < 0 {
        let errno = ffi::errno();
        return if errno == ffi::EAGAIN || errno == ffi::EINTR { Ok(None) } else { Err(errno) };
    }
    Ok(Some(usize::try_from(n).unwrap_or(0).min(buffer.len())))
}
