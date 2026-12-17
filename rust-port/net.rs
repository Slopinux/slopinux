//! Socket and address lookup support for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

use crate::ffi::{CString, c_char, c_int, c_void};
use crate::io::{self, BorrowedCursor, IoSlice, IoSliceMut};
use crate::net::{Ipv4Addr, Ipv6Addr, Shutdown, SocketAddr, SocketAddrV4, SocketAddrV6, ToSocketAddrs};
use crate::time::Duration;
use crate::fmt;
use core::mem::size_of;

const AF_INET: c_int = 2;
const AF_INET6: c_int = 10;
const SOCK_STREAM: c_int = 1;
const SOCK_DGRAM: c_int = 2;
const IPPROTO_IP: c_int = 0;
const IPPROTO_TCP: c_int = 6;
const SOL_SOCKET: c_int = 1;
const SO_REUSEADDR: c_int = 2;
const SO_ERROR: c_int = 4;
const SO_BROADCAST: c_int = 6;
const SO_KEEPALIVE: c_int = 9;
const IP_TTL: c_int = 2;
const IPPROTO_IPV6: c_int = 41;
const IPV6_UNICAST_HOPS: c_int = 16;
const IPV6_V6ONLY: c_int = 26;
const TCP_NODELAY: c_int = 1;
const MSG_PEEK: c_int = 2;
const MSG_NOSIGNAL: c_int = 0x4000;
const SHUT_RD: c_int = 0;
const SHUT_WR: c_int = 1;
const SHUT_RDWR: c_int = 2;
const EAI_SYSTEM: c_int = -11;

#[repr(C)]
#[derive(Copy, Clone, Default)]
struct StdAddr {
    family: c_int,
    port: u16,
    scope_id: u32,
    bytes: [u8; 16],
}

#[repr(C)]
struct StdAddrArray {
    count: usize,
    addrs: [StdAddr; 64],
}

const _: () = assert!(size_of::<StdAddr>() == 28);

unsafe extern "C" {
    fn slop_std_socket(domain: c_int, ty: c_int, protocol: c_int) -> c_int;
    fn slop_std_bind_addr(fd: c_int, addr: *const StdAddr) -> c_int;
    fn slop_std_connect_addr(fd: c_int, addr: *const StdAddr) -> c_int;
    fn slop_std_connect_timeout_addr(fd: c_int, addr: *const StdAddr, timeout_ms: c_int) -> c_int;
    fn slop_std_accept(fd: c_int, peer: *mut StdAddr) -> c_int;
    fn slop_std_get_addr(fd: c_int, peer: c_int, out: *mut StdAddr) -> c_int;
    fn slop_std_sendto_addr(fd: c_int, buf: *const c_void, len: usize, flags: c_int,
                            addr: *const StdAddr) -> isize;
    fn slop_std_recvfrom_addr(fd: c_int, buf: *mut c_void, len: usize, flags: c_int,
                              addr: *mut StdAddr) -> isize;
    fn slop_std_lookup_host(host: *const c_char, port: u16, socktype: c_int, protocol: c_int,
                            out: *mut StdAddrArray, gai_error: *mut c_int) -> c_int;
    fn slop_std_dup(fd: c_int) -> c_int;
    fn slop_std_set_nonblocking(fd: c_int, on: c_int) -> c_int;
    fn slop_std_setsockopt_int(fd: c_int, level: c_int, optname: c_int, val: c_int) -> c_int;
    fn slop_std_getsockopt_int(fd: c_int, level: c_int, optname: c_int, out: *mut c_int) -> c_int;
    fn slop_std_set_timeout(fd: c_int, send: c_int, sec: c_int, nsec: c_int) -> c_int;
    fn slop_std_get_timeout(fd: c_int, send: c_int, sec: *mut i64, nsec: *mut i64) -> c_int;
    fn slop_std_set_linger(fd: c_int, on: c_int, sec: c_int) -> c_int;
    fn slop_std_get_linger(fd: c_int, on: *mut c_int, sec: *mut c_int) -> c_int;
    fn listen(fd: c_int, backlog: c_int) -> c_int;
    fn close(fd: c_int) -> c_int;
    fn shutdown(fd: c_int, how: c_int) -> c_int;
}

fn last_err() -> io::Error { io::Error::last_os_error() }
fn unsupported<T>(what: &'static str) -> io::Result<T> {
    Err(io::Error::new(io::ErrorKind::Unsupported, what))
}
fn check(rc: c_int) -> io::Result<()> {
    if rc == 0 { Ok(()) } else { Err(last_err()) }
}
fn check_fd(rc: c_int) -> io::Result<c_int> {
    if rc >= 0 { Ok(rc) } else { Err(last_err()) }
}

fn family_of(addr: &SocketAddr) -> c_int {
    match addr { SocketAddr::V4(_) => AF_INET, SocketAddr::V6(_) => AF_INET6 }
}

fn encode(addr: &SocketAddr) -> StdAddr {
    let mut out = StdAddr::default();
    match addr {
        SocketAddr::V4(v4) => {
            out.family = AF_INET;
            out.port = v4.port();
            out.bytes[..4].copy_from_slice(&v4.ip().octets());
        }
        SocketAddr::V6(v6) => {
            out.family = AF_INET6;
            out.port = v6.port();
            out.scope_id = v6.scope_id();
            out.bytes.copy_from_slice(&v6.ip().octets());
        }
    }
    out
}

fn decode(addr: &StdAddr) -> io::Result<SocketAddr> {
    if addr.family == AF_INET {
        let ip = Ipv4Addr::new(addr.bytes[0], addr.bytes[1], addr.bytes[2], addr.bytes[3]);
        Ok(SocketAddr::V4(SocketAddrV4::new(ip, addr.port)))
    } else if addr.family == AF_INET6 {
        let ip = Ipv6Addr::from(addr.bytes);
        Ok(SocketAddr::V6(SocketAddrV6::new(ip, addr.port, 0, addr.scope_id)))
    } else {
        Err(io::const_error!(io::ErrorKind::InvalidData, "unsupported socket address family"))
    }
}

fn lookup(host: &str, port: u16, socktype: c_int, protocol: c_int) -> io::Result<Vec<SocketAddr>> {
    let c_host = CString::new(host.as_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "host contains NUL"))?;
    let mut array = StdAddrArray {
        count: 0,
        addrs: [StdAddr::default(); 64],
    };
    let mut gai = 0;
    // SAFETY: all pointers reference live stack buffers for this call.
    let rc = unsafe {
        slop_std_lookup_host(c_host.as_ptr(), port, socktype, protocol, &mut array, &mut gai)
    };
    if rc != 0 {
        if gai == EAI_SYSTEM {
            return Err(last_err());
        }
        return Err(io::const_error!(io::ErrorKind::NotFound, "host lookup failed"));
    }
    let mut result = Vec::with_capacity(array.count);
    for i in 0..array.count.min(64) {
        result.push(decode(&array.addrs[i])?);
    }
    Ok(result)
}

fn set_timeout(fd: c_int, send: bool, dur: Option<Duration>) -> io::Result<()> {
    let (sec, nsec) = match dur {
        Some(Duration::ZERO) => return Err(io::ErrorKind::InvalidInput.into()),
        Some(d) => (
            d.as_secs().min(i32::MAX as u64) as c_int,
            d.subsec_nanos() as c_int,
        ),
        None => (0, 0),
    };
    // SAFETY: fd is live and the timeout applies to this socket.
    check(unsafe { slop_std_set_timeout(fd, send as c_int, sec, nsec) })
}

fn get_timeout(fd: c_int, send: bool) -> io::Result<Option<Duration>> {
    let mut sec = 0i64;
    let mut nsec = 0i64;
    // SAFETY: both output pointers are valid locals.
    check(unsafe { slop_std_get_timeout(fd, send as c_int, &mut sec, &mut nsec) })?;
    if sec == 0 && nsec == 0 {
        Ok(None)
    } else {
        Ok(Some(Duration::new(sec.max(0) as u64, nsec.max(0).min(999_999_999) as u32)))
    }
}

fn set_int_opt(fd: c_int, level: c_int, opt: c_int, value: c_int) -> io::Result<()> {
    // SAFETY: fd is a live socket descriptor.
    check(unsafe { slop_std_setsockopt_int(fd, level, opt, value) })
}
fn get_int_opt(fd: c_int, level: c_int, opt: c_int) -> io::Result<c_int> {
    let mut value = 0;
    // SAFETY: value is a valid output int.
    check(unsafe { slop_std_getsockopt_int(fd, level, opt, &mut value) })?;
    Ok(value)
}

fn ttl_level(fd: c_int) -> io::Result<(c_int, c_int)> {
    let mut addr = StdAddr::default();
    // SAFETY: socket is live and addr is writable.
    check(unsafe { slop_std_get_addr(fd, 0, &mut addr) })?;
    if addr.family == AF_INET6 {
        Ok((IPPROTO_IPV6, IPV6_UNICAST_HOPS))
    } else {
        Ok((IPPROTO_IP, IP_TTL))
    }
}

fn take_error(fd: c_int) -> io::Result<Option<io::Error>> {
    let code = get_int_opt(fd, SOL_SOCKET, SO_ERROR)?;
    Ok(if code == 0 { None } else { Some(io::Error::from_raw_os_error(code)) })
}

pub struct TcpStream {
    fd: c_int,
}

impl TcpStream {
    pub fn connect<A: ToSocketAddrs>(addr: A) -> io::Result<TcpStream> {
        let mut last = None;
        for address in addr.to_socket_addrs()? {
            match Self::connect_one(&address, None) {
                Ok(stream) => return Ok(stream),
                Err(err) => last = Some(err),
            }
        }
        Err(last.unwrap_or_else(|| io::const_error!(
            io::ErrorKind::InvalidInput, "no addresses to connect to")))
    }

    fn connect_one(address: &SocketAddr, timeout_ms: Option<c_int>) -> io::Result<TcpStream> {
        let fd = check_fd(unsafe { slop_std_socket(family_of(address), SOCK_STREAM, 0) })?;
        let encoded = encode(address);
        let rc = match timeout_ms {
            Some(ms) => unsafe { slop_std_connect_timeout_addr(fd, &encoded, ms) },
            None => unsafe { slop_std_connect_addr(fd, &encoded) },
        };
        if rc != 0 {
            let err = last_err();
            unsafe { close(fd); }
            return Err(err);
        }
        Ok(TcpStream { fd })
    }

    pub fn connect_timeout(addr: &SocketAddr, timeout: Duration) -> io::Result<TcpStream> {
        if timeout.is_zero() { return Err(io::ErrorKind::InvalidInput.into()); }
        let ms = timeout.as_nanos().div_ceil(1_000_000).min(i32::MAX as u128) as c_int;
        Self::connect_one(addr, Some(ms))
    }

    pub fn set_read_timeout(&self, dur: Option<Duration>) -> io::Result<()> {
        set_timeout(self.fd, false, dur)
    }
    pub fn set_write_timeout(&self, dur: Option<Duration>) -> io::Result<()> {
        set_timeout(self.fd, true, dur)
    }
    pub fn read_timeout(&self) -> io::Result<Option<Duration>> {
        get_timeout(self.fd, false)
    }
    pub fn write_timeout(&self) -> io::Result<Option<Duration>> {
        get_timeout(self.fd, true)
    }
    pub fn peek(&self, buf: &mut [u8]) -> io::Result<usize> {
        // SAFETY: buf is writable; MSG_PEEK does not consume bytes.
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                MSG_PEEK, core::ptr::null_mut()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn read(&self, buf: &mut [u8]) -> io::Result<usize> {
        // SAFETY: buf is writable for its length.
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                0, core::ptr::null_mut()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn read_buf(&self, mut cursor: BorrowedCursor<'_, u8>) -> io::Result<()> {
        let buf = cursor.ensure_init();
        let n = self.read(buf)?;
        cursor.advance_checked(n);
        Ok(())
    }
    pub fn read_vectored(&self, bufs: &mut [IoSliceMut<'_>]) -> io::Result<usize> {
        if let Some(buf) = bufs.iter_mut().find(|b| !b.is_empty()) {
            self.read(&mut **buf)
        } else {
            Ok(0)
        }
    }
    pub fn is_read_vectored(&self) -> bool { false }
    pub fn write(&self, buf: &[u8]) -> io::Result<usize> {
        // SAFETY: send only reads these bytes until it returns.
        let n = unsafe { slop_std_sendto_addr(self.fd, buf.as_ptr().cast(), buf.len(),
                                              MSG_NOSIGNAL, core::ptr::null()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn write_vectored(&self, bufs: &[IoSlice<'_>]) -> io::Result<usize> {
        if let Some(buf) = bufs.iter().find(|b| !b.is_empty()) {
            self.write(buf)
        } else {
            Ok(0)
        }
    }
    pub fn is_write_vectored(&self) -> bool { false }
    pub fn peer_addr(&self) -> io::Result<SocketAddr> {
        let mut addr = StdAddr::default();
        // SAFETY: addr is writable and fd is live.
        check(unsafe { slop_std_get_addr(self.fd, 1, &mut addr) })?;
        decode(&addr)
    }
    pub fn socket_addr(&self) -> io::Result<SocketAddr> {
        let mut addr = StdAddr::default();
        // SAFETY: addr is writable and fd is live.
        check(unsafe { slop_std_get_addr(self.fd, 0, &mut addr) })?;
        decode(&addr)
    }
    pub fn shutdown(&self, how: Shutdown) -> io::Result<()> {
        let code = match how { Shutdown::Read => SHUT_RD, Shutdown::Write => SHUT_WR,
                               Shutdown::Both => SHUT_RDWR };
        // SAFETY: shutdown operates on this socket.
        check(unsafe { shutdown(self.fd, code) })
    }
    pub fn duplicate(&self) -> io::Result<TcpStream> {
        Ok(TcpStream { fd: check_fd(unsafe { slop_std_dup(self.fd) })? })
    }
    pub fn set_linger(&self, dur: Option<Duration>) -> io::Result<()> {
        let (on, sec) = match dur {
            Some(d) => (1, d.as_secs().min(i32::MAX as u64) as c_int),
            None => (0, 0),
        };
        // SAFETY: SO_LINGER consumes the two integers.
        check(unsafe { slop_std_set_linger(self.fd, on, sec) })
    }
    pub fn linger(&self) -> io::Result<Option<Duration>> {
        let mut on = 0;
        let mut sec = 0;
        // SAFETY: both output pointers are valid locals.
        check(unsafe { slop_std_get_linger(self.fd, &mut on, &mut sec) })?;
        Ok(if on == 0 { None } else { Some(Duration::from_secs(sec.max(0) as u64)) })
    }
    pub fn set_keepalive(&self, keepalive: bool) -> io::Result<()> {
        set_int_opt(self.fd, SOL_SOCKET, SO_KEEPALIVE, keepalive as c_int)
    }
    pub fn keepalive(&self) -> io::Result<bool> {
        Ok(get_int_opt(self.fd, SOL_SOCKET, SO_KEEPALIVE)? != 0)
    }
    pub fn set_nodelay(&self, nodelay: bool) -> io::Result<()> {
        set_int_opt(self.fd, IPPROTO_TCP, TCP_NODELAY, nodelay as c_int)
    }
    pub fn nodelay(&self) -> io::Result<bool> {
        Ok(get_int_opt(self.fd, IPPROTO_TCP, TCP_NODELAY)? != 0)
    }
    pub fn set_ttl(&self, ttl: u32) -> io::Result<()> {
        let (level, opt) = ttl_level(self.fd)?;
        set_int_opt(self.fd, level, opt, ttl as c_int)
    }
    pub fn ttl(&self) -> io::Result<u32> {
        let (level, opt) = ttl_level(self.fd)?;
        Ok(get_int_opt(self.fd, level, opt)? as u32)
    }
    pub fn take_error(&self) -> io::Result<Option<io::Error>> { take_error(self.fd) }
    pub fn set_nonblocking(&self, nonblocking: bool) -> io::Result<()> {
        // SAFETY: toggles O_NONBLOCK on this socket.
        check(unsafe { slop_std_set_nonblocking(self.fd, nonblocking as c_int) })
    }
}

impl Drop for TcpStream {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: TcpStream owns its descriptor.
            unsafe { close(self.fd); }
        }
    }
}

impl fmt::Debug for TcpStream {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("TcpStream").field("fd", &self.fd).finish()
    }
}

pub struct TcpListener {
    fd: c_int,
}

impl TcpListener {
    pub fn bind<A: ToSocketAddrs>(addr: A) -> io::Result<TcpListener> {
        let mut last = None;
        for address in addr.to_socket_addrs()? {
            let fd = match check_fd(unsafe { slop_std_socket(family_of(&address), SOCK_STREAM, 0) }) {
                Ok(fd) => fd,
                Err(err) => { last = Some(err); continue; }
            };
            let encoded = encode(&address);
            let result = (|| -> io::Result<()> {
                let _ = unsafe { slop_std_setsockopt_int(fd, SOL_SOCKET, SO_REUSEADDR, 1) };
                // SAFETY: fd is a live socket and encoded describes the bound address.
                check(unsafe { slop_std_bind_addr(fd, &encoded) })?;
                // SAFETY: listen marks the listener ready.
                check(unsafe { listen(fd, 128) })
            })();
            match result {
                Ok(()) => return Ok(TcpListener { fd }),
                Err(err) => {
                    unsafe { close(fd); }
                    last = Some(err);
                }
            }
        }
        Err(last.unwrap_or_else(|| io::const_error!(
            io::ErrorKind::InvalidInput, "no addresses to bind")))
    }
    pub fn socket_addr(&self) -> io::Result<SocketAddr> {
        let mut addr = StdAddr::default();
        // SAFETY: getsockname writes to this live output.
        check(unsafe { slop_std_get_addr(self.fd, 0, &mut addr) })?;
        decode(&addr)
    }
    pub fn accept(&self) -> io::Result<(TcpStream, SocketAddr)> {
        let mut peer = StdAddr::default();
        // SAFETY: accept allocates a connected fd and fills the peer address.
        let fd = check_fd(unsafe { slop_std_accept(self.fd, &mut peer) })?;
        Ok((TcpStream { fd }, decode(&peer)?))
    }
    pub fn duplicate(&self) -> io::Result<TcpListener> {
        Ok(TcpListener { fd: check_fd(unsafe { slop_std_dup(self.fd) })? })
    }
    pub fn set_ttl(&self, ttl: u32) -> io::Result<()> {
        let (level, opt) = ttl_level(self.fd)?;
        set_int_opt(self.fd, level, opt, ttl as c_int)
    }
    pub fn ttl(&self) -> io::Result<u32> {
        let (level, opt) = ttl_level(self.fd)?;
        Ok(get_int_opt(self.fd, level, opt)? as u32)
    }
    pub fn set_only_v6(&self, only_v6: bool) -> io::Result<()> {
        set_int_opt(self.fd, IPPROTO_IPV6, IPV6_V6ONLY, only_v6 as c_int)
    }
    pub fn only_v6(&self) -> io::Result<bool> {
        Ok(get_int_opt(self.fd, IPPROTO_IPV6, IPV6_V6ONLY)? != 0)
    }
    pub fn take_error(&self) -> io::Result<Option<io::Error>> { take_error(self.fd) }
    pub fn set_nonblocking(&self, nonblocking: bool) -> io::Result<()> {
        // SAFETY: toggles O_NONBLOCK on this listener.
        check(unsafe { slop_std_set_nonblocking(self.fd, nonblocking as c_int) })
    }
}

impl Drop for TcpListener {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: TcpListener owns its descriptor.
            unsafe { close(self.fd); }
        }
    }
}

impl fmt::Debug for TcpListener {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("TcpListener").field("fd", &self.fd).finish()
    }
}

pub struct UdpSocket {
    fd: c_int,
}

impl UdpSocket {
    pub fn bind<A: ToSocketAddrs>(addr: A) -> io::Result<UdpSocket> {
        let mut last = None;
        for address in addr.to_socket_addrs()? {
            let fd = match check_fd(unsafe { slop_std_socket(family_of(&address), SOCK_DGRAM, 0) }) {
                Ok(fd) => fd,
                Err(err) => { last = Some(err); continue; }
            };
            let encoded = encode(&address);
            match check(unsafe { slop_std_bind_addr(fd, &encoded) }) {
                Ok(()) => return Ok(UdpSocket { fd }),
                Err(err) => { unsafe { close(fd); } last = Some(err); }
            }
        }
        Err(last.unwrap_or_else(|| io::const_error!(
            io::ErrorKind::InvalidInput, "no addresses to bind")))
    }
    pub fn peer_addr(&self) -> io::Result<SocketAddr> {
        let mut addr = StdAddr::default();
        check(unsafe { slop_std_get_addr(self.fd, 1, &mut addr) })?;
        decode(&addr)
    }
    pub fn socket_addr(&self) -> io::Result<SocketAddr> {
        let mut addr = StdAddr::default();
        check(unsafe { slop_std_get_addr(self.fd, 0, &mut addr) })?;
        decode(&addr)
    }
    pub fn recv_from(&self, buf: &mut [u8]) -> io::Result<(usize, SocketAddr)> {
        let mut addr = StdAddr::default();
        // SAFETY: buf and addr are writable for the duration of the call.
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                0, &mut addr) };
        if n < 0 { return Err(last_err()); }
        Ok((n as usize, decode(&addr)?))
    }
    pub fn peek_from(&self, buf: &mut [u8]) -> io::Result<(usize, SocketAddr)> {
        let mut addr = StdAddr::default();
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                MSG_PEEK, &mut addr) };
        if n < 0 { return Err(last_err()); }
        Ok((n as usize, decode(&addr)?))
    }
    pub fn send_to(&self, buf: &[u8], addr: &SocketAddr) -> io::Result<usize> {
        let encoded = encode(addr);
        // SAFETY: all buffers live across this synchronous call.
        let n = unsafe { slop_std_sendto_addr(self.fd, buf.as_ptr().cast(), buf.len(),
                                              0, &encoded) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn duplicate(&self) -> io::Result<UdpSocket> {
        Ok(UdpSocket { fd: check_fd(unsafe { slop_std_dup(self.fd) })? })
    }
    pub fn set_read_timeout(&self, dur: Option<Duration>) -> io::Result<()> {
        set_timeout(self.fd, false, dur)
    }
    pub fn set_write_timeout(&self, dur: Option<Duration>) -> io::Result<()> {
        set_timeout(self.fd, true, dur)
    }
    pub fn read_timeout(&self) -> io::Result<Option<Duration>> { get_timeout(self.fd, false) }
    pub fn write_timeout(&self) -> io::Result<Option<Duration>> { get_timeout(self.fd, true) }
    pub fn set_broadcast(&self, broadcast: bool) -> io::Result<()> {
        set_int_opt(self.fd, SOL_SOCKET, SO_BROADCAST, broadcast as c_int)
    }
    pub fn broadcast(&self) -> io::Result<bool> {
        Ok(get_int_opt(self.fd, SOL_SOCKET, SO_BROADCAST)? != 0)
    }
    pub fn set_multicast_loop_v4(&self, _: bool) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn multicast_loop_v4(&self) -> io::Result<bool> { unsupported("multicast unavailable") }
    pub fn set_multicast_ttl_v4(&self, _: u32) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn multicast_ttl_v4(&self) -> io::Result<u32> { unsupported("multicast unavailable") }
    pub fn set_multicast_loop_v6(&self, _: bool) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn multicast_loop_v6(&self) -> io::Result<bool> { unsupported("multicast unavailable") }
    pub fn join_multicast_v4(&self, _: &Ipv4Addr, _: &Ipv4Addr) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn join_multicast_v6(&self, _: &Ipv6Addr, _: u32) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn leave_multicast_v4(&self, _: &Ipv4Addr, _: &Ipv4Addr) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn leave_multicast_v6(&self, _: &Ipv6Addr, _: u32) -> io::Result<()> { unsupported("multicast unavailable") }
    pub fn set_ttl(&self, ttl: u32) -> io::Result<()> {
        let (level, opt) = ttl_level(self.fd)?;
        set_int_opt(self.fd, level, opt, ttl as c_int)
    }
    pub fn ttl(&self) -> io::Result<u32> {
        let (level, opt) = ttl_level(self.fd)?;
        Ok(get_int_opt(self.fd, level, opt)? as u32)
    }
    pub fn take_error(&self) -> io::Result<Option<io::Error>> { take_error(self.fd) }
    pub fn set_nonblocking(&self, nonblocking: bool) -> io::Result<()> {
        check(unsafe { slop_std_set_nonblocking(self.fd, nonblocking as c_int) })
    }
    pub fn recv(&self, buf: &mut [u8]) -> io::Result<usize> {
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                0, core::ptr::null_mut()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn peek(&self, buf: &mut [u8]) -> io::Result<usize> {
        let n = unsafe { slop_std_recvfrom_addr(self.fd, buf.as_mut_ptr().cast(), buf.len(),
                                                MSG_PEEK, core::ptr::null_mut()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn send(&self, buf: &[u8]) -> io::Result<usize> {
        let n = unsafe { slop_std_sendto_addr(self.fd, buf.as_ptr().cast(), buf.len(),
                                              0, core::ptr::null()) };
        if n < 0 { Err(last_err()) } else { Ok(n as usize) }
    }
    pub fn connect<A: ToSocketAddrs>(&self, addr: A) -> io::Result<()> {
        let mut last = None;
        for address in addr.to_socket_addrs()? {
            let encoded = encode(&address);
            let rc = unsafe { slop_std_connect_addr(self.fd, &encoded) };
            if rc == 0 { return Ok(()); }
            last = Some(last_err());
        }
        Err(last.unwrap_or_else(|| io::const_error!(io::ErrorKind::InvalidInput, "no addresses to connect to")))
    }
}

impl Drop for UdpSocket {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: UdpSocket owns its descriptor.
            unsafe { close(self.fd); }
        }
    }
}

impl fmt::Debug for UdpSocket {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("UdpSocket").field("fd", &self.fd).finish()
    }
}

pub struct LookupHost {
    addrs: Vec<SocketAddr>,
    index: usize,
}

impl Iterator for LookupHost {
    type Item = SocketAddr;
    fn next(&mut self) -> Option<SocketAddr> {
        let item = self.addrs.get(self.index).copied();
        if item.is_some() { self.index += 1; }
        item
    }
}

pub fn lookup_host(host: &str, port: u16) -> io::Result<LookupHost> {
    let addrs = lookup(host, port, SOCK_STREAM, 0)?;
    Ok(LookupHost { addrs, index: 0 })
}
