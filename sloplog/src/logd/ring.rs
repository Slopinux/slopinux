//! The journal's in-memory ring: the last [`RING_ENTRIES`] records, oldest first.
//! The storage is a fixed array that lives for the whole process, so adding a record
//! never allocates; the oldest record is overwritten when the ring is full.

use crate::protocol::{ENTRY_MAX, RING_ENTRIES, SERVICE_MAX};

/// The output stream a record came from.
#[derive(Copy, Clone, PartialEq, Eq)]
pub enum Stream {
    Out,
    Err,
}

impl Stream {
    /// The wire name: `out` or `err`.
    pub fn name(self) -> &'static [u8] {
        match self {
            Stream::Out => b"out",
            Stream::Err => b"err",
        }
    }

    pub fn from_name(name: &[u8]) -> Option<Stream> {
        match name {
            b"out" => Some(Stream::Out),
            b"err" => Some(Stream::Err),
            _ => None,
        }
    }
}

/// A service name of at most `SERVICE_MAX - 1` bytes, stored inline.
#[derive(Copy, Clone)]
pub struct Service {
    bytes: [u8; SERVICE_MAX],
    len: usize,
}

impl Service {
    pub const EMPTY: Service = Service { bytes: [0; SERVICE_MAX], len: 0 };

    /// `None` if `name` is too long.
    pub fn new(name: &[u8]) -> Option<Service> {
        if name.len() >= SERVICE_MAX {
            return None;
        }
        let mut service = Service::EMPTY;
        service.bytes[..name.len()].copy_from_slice(name);
        service.len = name.len();
        Some(service)
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.bytes[..self.len]
    }
}

/// What a record header says about its payload's origin.
#[derive(Copy, Clone)]
pub struct Origin {
    pub timestamp: u64,
    /// The pid field as the sender wrote it, reinterpreted as a signed int: a value
    /// above `i32::MAX` is stored (and answered) as a negative number.
    pub pid: i32,
    pub service: Service,
    pub stream: Stream,
}

impl Origin {
    pub const EMPTY: Origin =
        Origin { timestamp: 0, pid: 0, service: Service::EMPTY, stream: Stream::Out };
}

pub struct Entry {
    pub seq: u64,
    pub origin: Origin,
    len: usize,
    data: [u8; ENTRY_MAX],
}

impl Entry {
    const EMPTY: Entry = Entry { seq: 0, origin: Origin::EMPTY, len: 0, data: [0; ENTRY_MAX] };

    pub fn data(&self) -> &[u8] {
        &self.data[..self.len]
    }
}

pub struct Ring {
    entries: [Entry; RING_ENTRIES],
    /// Index of the oldest record.
    start: usize,
    count: usize,
    /// How many sequence numbers were handed out; the next record gets this plus
    /// one, so the first is 1. (Counted from zero so that an empty ring is all zero
    /// bytes: a static with any other byte in it is stored in the binary's file.)
    issued: u64,
    /// Records evicted to make room, saturating at `u64::MAX`.
    dropped: u64,
}

impl Ring {
    pub const fn new() -> Ring {
        Ring {
            entries: [Entry::EMPTY; RING_ENTRIES],
            start: 0,
            count: 0,
            issued: 0,
            dropped: 0,
        }
    }

    /// Sequence number of the next record.
    pub fn next_seq(&self) -> u64 {
        // A 64-bit counter cannot wrap in practice; if it ever did, it would wrap
        // as the unsigned counter of the wire format does.
        self.issued.wrapping_add(1)
    }

    pub fn dropped(&self) -> u64 {
        self.dropped
    }

    /// Stores a record, evicting the oldest one if the ring is full. A payload longer
    /// than [`ENTRY_MAX`] is cut to that length (the ingest parser never passes one).
    pub fn add(&mut self, origin: &Origin, data: &[u8]) {
        let len = data.len().min(ENTRY_MAX);
        if self.count == RING_ENTRIES {
            self.start = (self.start + 1) % RING_ENTRIES;
            self.count -= 1;
            self.dropped = self.dropped.saturating_add(1);
        }
        let entry = &mut self.entries[(self.start + self.count) % RING_ENTRIES];
        self.issued = self.issued.wrapping_add(1);
        entry.seq = self.issued;
        entry.origin = *origin;
        entry.len = len;
        entry.data[..len].copy_from_slice(&data[..len]);
        self.count += 1;
    }

    /// The stored records, oldest first.
    pub fn iter(&self) -> impl Iterator<Item = &Entry> {
        (0..self.count).map(move |i| &self.entries[(self.start + i) % RING_ENTRIES])
    }
}
