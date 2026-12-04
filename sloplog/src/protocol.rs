//! Journal wire format (D-019), shared by `sloplogd`, `sloplog` and slopinit's log
//! forwarder (each includes this file with `#[path]`). Both channels are Unix stream
//! sockets under `/run/slop`.
//!
//! Ingest record:
//!
//! ```text
//! RECORD <timestamp_ns> <pid> <service> <stream> <len>\n<len raw bytes>
//! ```
//!
//! Query request (one line):
//!
//! ```text
//! QUERY [service=NAME] [tail=N] [after=SEQ] [limit=N]\n
//! ```
//!
//! Query response:
//!
//! ```text
//! ENTRY <seq> <timestamp_ns> <pid> <service> <stream> <len>\n<len raw bytes>
//! ...
//! END <next_seq> <dropped>\n
//! ```
//!
//! Every field is ASCII. Service names contain no spaces and stream is `out` or
//! `err`. Header and request lines are C strings on the wire: a NUL byte ends the
//! line's text, and fields are separated by runs of spaces.

use alloc::vec::Vec;
use core::fmt;

use sloplibc::cstr::until_nul;

pub const SOCKET_DIR: &[u8] = b"/run/slop";
/// Overrides [`SOCKET_DIR`]; the host tests use it to run the journal unprivileged.
pub const SOCKET_DIR_ENV: &[u8] = b"SLOPLOG_SOCKET_DIR";
pub const INGEST_SOCKET: &[u8] = b"/run/slop/log.sock";
pub const QUERY_SOCKET: &[u8] = b"/run/slop/logq.sock";
/// File names of the two sockets inside the socket directory.
pub const INGEST_NAME: &[u8] = b"log.sock";
pub const QUERY_NAME: &[u8] = b"logq.sock";
/// Largest record payload.
pub const ENTRY_MAX: usize = 4096;
pub const HEADER_MAX: usize = 256;
/// Records the daemon keeps; older ones are dropped.
pub const RING_ENTRIES: usize = 512;
/// Size of a service name field, terminator included: names are at most 63 bytes.
pub const SERVICE_MAX: usize = 64;
/// Size of `sun_path`, terminator included (unix(7)).
pub const SOCKET_PATH_MAX: usize = 108;

/// Parses an unsigned decimal number: one or more ASCII digits, nothing else (no
/// sign, no spaces). `None` if the text is empty, has another byte, or does not fit
/// in 64 bits.
pub fn parse_u64(text: &[u8]) -> Option<u64> {
    if text.is_empty() {
        return None;
    }
    let mut number: u64 = 0;
    for &byte in text {
        if !byte.is_ascii_digit() {
            return None;
        }
        number = number.checked_mul(10)?.checked_add(u64::from(byte - b'0'))?;
    }
    Some(number)
}

/// [`parse_u64`] limited to 32 bits.
pub fn parse_u32(text: &[u8]) -> Option<u32> {
    parse_u64(text).and_then(|number| u32::try_from(number).ok())
}

/// The space-separated fields of a header or request line: the text before the
/// first NUL, split at spaces, with empty fields skipped (so leading, trailing and
/// repeated spaces separate nothing).
pub fn fields(line: &[u8]) -> impl Iterator<Item = &[u8]> {
    until_nul(line).split(|&byte| byte == b' ').filter(|field| !field.is_empty())
}

/// A line built in a fixed buffer of `N` bytes, like `snprintf` into a `char[N]`:
/// the text may use at most `N - 1` bytes (the C programs kept room for the NUL).
/// Anything that does not fit marks the line as overflowed instead of growing it.
pub struct LineBuf<const N: usize> {
    buf: [u8; N],
    len: usize,
    overflow: bool,
}

impl<const N: usize> LineBuf<N> {
    pub const fn new() -> Self {
        LineBuf { buf: [0; N], len: 0, overflow: false }
    }

    /// Appends raw bytes (service names and paths need not be UTF-8).
    pub fn push(&mut self, bytes: &[u8]) {
        let end = self.len.checked_add(bytes.len());
        match end {
            Some(end) if !self.overflow && end < N => {
                self.buf[self.len..end].copy_from_slice(bytes);
                self.len = end;
            }
            _ => self.overflow = true,
        }
    }

    /// The text, or `None` if something did not fit.
    pub fn get(&self) -> Option<&[u8]> {
        if self.overflow {
            None
        } else {
            Some(&self.buf[..self.len])
        }
    }
}

impl<const N: usize> fmt::Write for LineBuf<N> {
    fn write_str(&mut self, text: &str) -> fmt::Result {
        self.push(text.as_bytes());
        Ok(())
    }
}

/// `<dir>/<name>` as a socket path, or `None` if it does not fit in `sun_path`.
pub fn socket_path(dir: &[u8], name: &[u8]) -> Option<Vec<u8>> {
    let mut path = LineBuf::<SOCKET_PATH_MAX>::new();
    path.push(dir);
    path.push(b"/");
    path.push(name);
    path.get().map(<[u8]>::to_vec)
}
