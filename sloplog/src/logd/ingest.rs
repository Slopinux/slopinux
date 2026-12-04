//! The ingest connection: framed records from slopinit (D-019).
//!
//! One writer is served at a time; further connections wait in the listen backlog
//! until it disconnects. Input is untrusted: a malformed header, or a header line that
//! does not fit in the receive buffer, closes the connection and keeps the records
//! already stored. A record cut short by a disconnect is discarded.

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};

use crate::protocol::{fields, parse_u32, parse_u64, ENTRY_MAX, HEADER_MAX};
use crate::ring::{Origin, Ring, Service, Stream};

const BUFFER_SIZE: usize = HEADER_MAX + ENTRY_MAX;

pub struct Ingest {
    /// The connected writer, if there is one. (`None` rather than -1: the daemon's
    /// static state must start as all zero bytes to stay out of the binary's file.)
    pub fd: Option<Fd>,
    /// Received bytes not yet consumed: `buffer[..len]`.
    buffer: [u8; BUFFER_SIZE],
    len: usize,
    /// A header has been parsed and its payload is being collected.
    have_header: bool,
    origin: Origin,
    payload_len: usize,
    payload_used: usize,
    payload: [u8; ENTRY_MAX],
}

/// Parses a header line (without its newline). `None` for anything but exactly
/// `RECORD <u64> <u32> <service> out|err <len>` with a service name shorter than
/// `SERVICE_MAX` and `len <= ENTRY_MAX`.
fn parse_header(line: &[u8]) -> Option<(Origin, usize)> {
    let mut fields = fields(line);
    let tag = fields.next()?;
    let stamp = fields.next()?;
    let pid = fields.next()?;
    let service = fields.next()?;
    let stream = fields.next()?;
    let len = fields.next()?;
    if tag != b"RECORD" || fields.next().is_some() {
        return None;
    }
    let timestamp = parse_u64(stamp)?;
    let pid = parse_u32(pid)?;
    let payload_len = parse_u32(len)?;
    let service = Service::new(service)?;
    let stream = Stream::from_name(stream)?;
    let payload_len = usize::try_from(payload_len).ok().filter(|&n| n <= ENTRY_MAX)?;
    // The pid is reinterpreted as a C int, as the journal has always stored it.
    let pid = pid as i32;
    Some((Origin { timestamp, pid, service, stream }, payload_len))
}

impl Ingest {
    pub const fn new() -> Ingest {
        Ingest {
            fd: None,
            buffer: [0; BUFFER_SIZE],
            len: 0,
            have_header: false,
            origin: Origin::EMPTY,
            payload_len: 0,
            payload_used: 0,
            payload: [0; ENTRY_MAX],
        }
    }

    /// Takes a newly accepted writer, dropping the current one if there is one.
    pub fn connect(&mut self, fd: Fd) {
        if let Some(old) = self.fd {
            let _ = fd::close(old);
        }
        self.fd = Some(fd);
        self.len = 0;
        self.have_header = false;
    }

    fn disconnect(&mut self) {
        if let Some(fd) = self.fd.take() {
            let _ = fd::close(fd);
        }
        self.len = 0;
        self.have_header = false;
    }

    /// Reads what the writer has sent and stores every complete record. Returns when
    /// the socket has no more data or the connection was closed.
    pub fn read(&mut self, ring: &mut Ring) {
        while self.len < BUFFER_SIZE {
            let Some(writer) = self.fd else {
                break;
            };
            match fd::read(writer, &mut self.buffer[self.len..]) {
                Ok(0) => {
                    self.disconnect();
                    return;
                }
                Ok(n) => {
                    self.len += n;
                    self.process(ring);
                }
                Err(Errno::EINTR) => {}
                Err(Errno::EAGAIN) => return,
                Err(_) => {
                    self.disconnect();
                    return;
                }
            }
        }
        if self.len == BUFFER_SIZE {
            // A header line that cannot fit is a protocol violation.
            self.disconnect();
        }
    }

    /// Consumes complete headers and payload bytes from the buffer.
    fn process(&mut self, ring: &mut Ring) {
        loop {
            if !self.have_header {
                let Some(newline) = self.buffer[..self.len].iter().position(|&b| b == b'\n')
                else {
                    return;
                };
                let Some((origin, payload_len)) = parse_header(&self.buffer[..newline]) else {
                    self.disconnect();
                    return;
                };
                self.origin = origin;
                self.payload_len = payload_len;
                self.payload_used = 0;
                let used = newline + 1;
                self.buffer.copy_within(used..self.len, 0);
                self.len -= used;
                self.have_header = true;
            }
            if self.payload_len == 0 {
                ring.add(&self.origin, &[]);
                self.have_header = false;
                continue;
            }
            if self.len > 0 {
                let need = self.payload_len - self.payload_used;
                let take = self.len.min(need);
                let end = self.payload_used + take;
                self.payload[self.payload_used..end].copy_from_slice(&self.buffer[..take]);
                self.payload_used = end;
                self.buffer.copy_within(take..self.len, 0);
                self.len -= take;
                if self.payload_used == self.payload_len {
                    ring.add(&self.origin, &self.payload[..self.payload_len]);
                    self.have_header = false;
                    self.payload_len = 0;
                    continue;
                }
            }
            return;
        }
    }
}
