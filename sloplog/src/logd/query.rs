//! Snapshot queries from `sloplog` (D-019). Each connection carries one request line
//! and gets the matching records and an `END` line; the daemon answers it before it
//! does anything else, so a client gets at most one second per read to send its
//! request. A malformed request, or a bad `tail`, `limit` or `after` value, closes the
//! connection without an answer; unknown fields are ignored.

use core::fmt::Write;

use sloplibc::fd::{self, Fd};
use sloplibc::poll::{poll, PollFd, POLLIN};

use crate::protocol::{fields, parse_u32, parse_u64, LineBuf, HEADER_MAX};
use crate::ring::{Entry, Ring};

const REQUEST_MAX: usize = 256;
/// How long a read of the request may wait, in milliseconds.
const REQUEST_TIMEOUT_MS: i32 = 1000;

/// Reads the request into `line`. It must arrive as at most `REQUEST_MAX - 1` bytes
/// whose last byte is the newline: bytes after the newline in the same read make the
/// request invalid. Returns the length including the newline.
fn read_request(fd: Fd, line: &mut [u8; REQUEST_MAX]) -> Option<usize> {
    let mut used = 0;
    while used + 1 < REQUEST_MAX {
        let mut pfd = [PollFd::new(fd, POLLIN)];
        match poll(&mut pfd, REQUEST_TIMEOUT_MS) {
            Ok(n) if n > 0 => {}
            _ => return None,
        }
        match fd::read(fd, &mut line[used..REQUEST_MAX - 1]) {
            Ok(n) if n > 0 => used += n,
            _ => return None,
        }
        if line[..used].contains(&b'\n') {
            break;
        }
    }
    if used == 0 || line[used - 1] != b'\n' {
        return None;
    }
    Some(used)
}

struct Request<'a> {
    service: Option<&'a [u8]>,
    tail: u32,
    limit: u32,
    after: u64,
}

impl Request<'_> {
    fn matches(&self, entry: &Entry) -> bool {
        entry.seq > self.after && self.service.is_none_or(|name| name == entry.origin.service.as_bytes())
    }
}

fn parse_request(line: &[u8]) -> Option<Request<'_>> {
    let mut fields = fields(line);
    if fields.next()? != b"QUERY" {
        return None;
    }
    let mut request = Request { service: None, tail: 0, limit: 0, after: 0 };
    for field in fields {
        if let Some(name) = field.strip_prefix(b"service=") {
            request.service = Some(name);
        } else if let Some(value) = field.strip_prefix(b"tail=") {
            request.tail = parse_u32(value)?;
        } else if let Some(value) = field.strip_prefix(b"limit=") {
            request.limit = parse_u32(value)?;
        } else if let Some(value) = field.strip_prefix(b"after=") {
            request.after = parse_u64(value)?;
        }
    }
    Some(request)
}

/// Sends one record. `None` if the client cannot take it.
fn send_entry(fd: Fd, entry: &Entry) -> Option<()> {
    let origin = &entry.origin;
    let mut header = LineBuf::<HEADER_MAX>::new();
    let _ = write!(header, "ENTRY {} {} {} ", entry.seq, origin.timestamp, origin.pid);
    header.push(origin.service.as_bytes());
    header.push(b" ");
    header.push(origin.stream.name());
    let _ = writeln!(header, " {}", entry.data().len());
    fd::write_all(fd, header.get()?).ok()?;
    fd::write_all(fd, entry.data()).ok()
}

fn answer(fd: Fd, ring: &Ring) {
    let mut line = [0u8; REQUEST_MAX];
    let Some(used) = read_request(fd, &mut line) else {
        return;
    };
    let Some(request) = parse_request(&line[..used - 1]) else {
        return;
    };

    let total = ring.iter().filter(|entry| request.matches(entry)).count();
    let tail = usize::try_from(request.tail).unwrap_or(usize::MAX);
    let skip = if tail != 0 && total > tail { total - tail } else { 0 };
    // limit=0 means no limit.
    let limit = match usize::try_from(request.limit) {
        Ok(0) | Err(_) => usize::MAX,
        Ok(limit) => limit,
    };
    for entry in ring.iter().filter(|entry| request.matches(entry)).skip(skip).take(limit) {
        if send_entry(fd, entry).is_none() {
            return;
        }
    }

    let mut end = LineBuf::<HEADER_MAX>::new();
    let _ = writeln!(end, "END {} {}", ring.next_seq(), ring.dropped());
    if let Some(text) = end.get() {
        let _ = fd::write_all(fd, text);
    }
}

/// Answers the query on the accepted connection `fd` and closes it.
pub fn handle(fd: Fd, ring: &Ring) {
    answer(fd, ring);
    let _ = fd::close(fd);
}
