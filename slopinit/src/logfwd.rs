//! PID 1's journal client (D-019). Each record is queued whole, framed as sloplogd's
//! ingest channel expects:
//!
//! ```text
//! RECORD <timestamp_ns> <pid> <service> <stream> <len>\n<len raw bytes>
//! ```
//!
//! A partly sent record is dropped when a connection dies, so a new connection always
//! starts at a `RECORD` header. The socket is non-blocking and a dead or slow sloplogd
//! never blocks PID 1.
//!
//! The queue is one fixed buffer, not a heap list: PID 1 does not allocate while it
//! runs (D-040). At most [`QUEUE_MAX`] unsent bytes are kept; a record that does not
//! fit is dropped and counted, and the count is reported to the journal once the
//! queue has drained.

use sloplibc::env;
use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::global::Global;
use sloplibc::process;
use sloplibc::socket::{self, AF_UNIX, MSG_NOSIGNAL, SOCK_CLOEXEC, SOCK_NONBLOCK, SOCK_STREAM, UNIX_PATH_MAX};

use crate::text::{put, Text};
use crate::util;

// The journal's wire format limits and socket location (sloplogd is the other end).
const SOCKET_DIR: &[u8] = b"/run/slop";
/// Environment variable that overrides the socket directory (used by the tests).
const SOCKET_DIR_ENV: &[u8] = b"SLOPLOG_SOCKET_DIR";
/// Largest record body; longer data is cut.
const ENTRY_MAX: usize = 4096;
/// Size of the buffer a record header must fit in, terminator included.
const HEADER_MAX: usize = 256;

/// Most unsent bytes (headers and bodies) the queue holds.
const QUEUE_MAX: usize = 65536;

/// Each queued record is stored as a two-byte length followed by its bytes.
const LEN_PREFIX: usize = 2;

/// Size of the queue's buffer. Besides the `QUEUE_MAX` unsent bytes it holds the part
/// of the first record that is already sent (the record stays in place until it is
/// complete) and one length prefix per record. A record is at least 20 bytes (the
/// shortest header and one byte of data), so `QUEUE_MAX / 2` covers both with room to
/// spare; a record that still does not fit is dropped like any other overflow.
const STORAGE: usize = QUEUE_MAX + QUEUE_MAX / 2;

const _: () = assert!(HEADER_MAX + ENTRY_MAX <= u16::MAX as usize);
const _: () = assert!(STORAGE >= QUEUE_MAX + HEADER_MAX + ENTRY_MAX + (QUEUE_MAX / 20 + 1) * LEN_PREFIX);

struct Forwarder {
    /// Whether `fd` is a connection to sloplogd.
    connected: bool,
    fd: Fd,
    /// `storage[start..end]` holds the queued records, oldest first.
    start: usize,
    end: usize,
    /// Bytes of the first record that are already sent.
    head_sent: usize,
    /// Unsent bytes in the queue.
    queued_bytes: usize,
    /// Bytes lost since the last report to the journal.
    dropped_bytes: u64,
    #[cfg(slop_fault_injection)]
    test: TestHooks,
    storage: [u8; STORAGE],
}

/// Fault injection for the host regression test (never compiled into slopinit).
#[cfg(slop_fault_injection)]
struct TestHooks {
    /// Largest number of bytes passed to one `send`; 0 for no limit.
    send_limit: usize,
    /// Return from `flush` after one successful `send`.
    single_send: bool,
    /// Treat the next `send` as a lost connection.
    fail_next_send: bool,
}

// All zero, so the buffer costs nothing in the binary.
static FORWARDER: Global<Forwarder> = Global::new(Forwarder {
    connected: false,
    fd: 0,
    start: 0,
    end: 0,
    head_sent: 0,
    queued_bytes: 0,
    dropped_bytes: 0,
    #[cfg(slop_fault_injection)]
    test: TestHooks { send_limit: 0, single_send: false, fail_next_send: false },
    storage: [0; STORAGE],
});

/// The path of sloplogd's ingest socket, or `None` if it is too long for a socket
/// address.
fn socket_path() -> Option<Text<UNIX_PATH_MAX>> {
    let mut path = Text::<UNIX_PATH_MAX>::new();
    let mut overridden = false;
    // The environment is walked in place; nothing is copied to the heap.
    env::for_each(|entry| {
        if overridden {
            return;
        }
        let value = entry.strip_prefix(SOCKET_DIR_ENV).and_then(|rest| rest.strip_prefix(b"="));
        if let Some(directory) = value {
            overridden = true;
            put!(path, directory);
        }
    });
    if !overridden {
        put!(path, SOCKET_DIR);
    }
    put!(path, "/log.sock");
    (!path.truncated()).then_some(path)
}

impl Forwarder {
    fn clear_queue(&mut self) {
        self.start = 0;
        self.end = 0;
        self.head_sent = 0;
        self.queued_bytes = 0;
    }

    fn connect(&mut self) {
        if self.connected {
            return;
        }
        let Some(path) = socket_path() else { return };
        let Ok(fd) = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0) else {
            return;
        };
        if socket::connect_unix(fd, path.as_bytes()).is_err() {
            let _ = fd::close(fd);
            return;
        }
        self.fd = fd;
        self.connected = true;
    }

    fn count_dropped(&mut self, len: usize) {
        self.dropped_bytes = self.dropped_bytes.saturating_add(len as u64);
    }

    /// Copies `bytes` to the end of the queue's buffer. The caller has checked that
    /// they fit.
    fn append(&mut self, bytes: &[u8]) {
        let end = self.end.saturating_add(bytes.len());
        if let Some(target) = self.storage.get_mut(self.end..end) {
            for (to, from) in target.iter_mut().zip(bytes) {
                *to = *from;
            }
            self.end = end;
        }
    }

    fn record(&mut self, service: &[u8], pid: i32, stream: &[u8], data: &[u8]) {
        if data.is_empty() {
            return;
        }
        let data = data.get(..ENTRY_MAX).unwrap_or(data);
        let mut header = Text::<HEADER_MAX>::new();
        put!(header, "RECORD ", util::realtime_ns(), " ", pid, " ", service, " ", stream, " ", data.len(), "\n");
        if header.truncated() {
            return;
        }
        let total = header.len().saturating_add(data.len());
        if total > QUEUE_MAX || self.queued_bytes.saturating_add(total) > QUEUE_MAX {
            self.count_dropped(total);
            return;
        }

        let needed = LEN_PREFIX.saturating_add(total);
        if STORAGE.saturating_sub(self.end) < needed {
            // Move the queue to the front of the buffer to reclaim what was sent.
            if self.start <= self.end && self.end <= STORAGE {
                self.storage.copy_within(self.start..self.end, 0);
                self.end = self.end.saturating_sub(self.start);
                self.start = 0;
            } else {
                self.clear_queue();
            }
        }
        let Ok(prefix) = u16::try_from(total) else { return };
        if STORAGE.saturating_sub(self.end) < needed {
            self.count_dropped(total);
            return;
        }
        self.append(&prefix.to_le_bytes());
        self.append(header.as_bytes());
        self.append(data);
        self.queued_bytes = self.queued_bytes.saturating_add(total);
    }

    /// The first queued record: where its bytes start in the buffer and how many
    /// there are.
    fn head(&self) -> Option<(usize, usize)> {
        if self.start >= self.end {
            return None;
        }
        let low = *self.storage.get(self.start)?;
        let high = *self.storage.get(self.start.saturating_add(1))?;
        Some((self.start.saturating_add(LEN_PREFIX), usize::from(u16::from_le_bytes([low, high]))))
    }

    /// Removes the first record, sent or not.
    fn pop(&mut self) {
        let Some((data_start, len)) = self.head() else { return };
        self.queued_bytes = self.queued_bytes.saturating_sub(len.saturating_sub(self.head_sent));
        self.start = data_start.saturating_add(len);
        self.head_sent = 0;
        if self.start >= self.end {
            self.start = 0;
            self.end = 0;
        }
    }

    /// A new connection must start at a record boundary: the unsent tail of a partly
    /// sent record is lost.
    fn connection_lost(&mut self) {
        if let Some((_, len)) = self.head() {
            if self.head_sent != 0 {
                self.count_dropped(len.saturating_sub(self.head_sent));
                self.pop();
            }
        }
        if self.connected {
            let _ = fd::close(self.fd);
        }
        self.connected = false;
    }

    fn flush(&mut self) {
        self.connect();
        while self.connected {
            let Some((data_start, len)) = self.head() else { break };
            let from = data_start.saturating_add(self.head_sent);
            #[allow(unused_mut)] // changed only by the fault-injection hooks
            let mut to = data_start.saturating_add(len);
            #[cfg(slop_fault_injection)]
            {
                if self.test.fail_next_send {
                    self.test.fail_next_send = false;
                    self.connection_lost();
                    return;
                }
                if self.test.send_limit != 0 && to.saturating_sub(from) > self.test.send_limit {
                    to = from.saturating_add(self.test.send_limit);
                }
            }
            let Some(chunk) = self.storage.get(from..to) else {
                // The queue's bookkeeping is inconsistent; start over empty.
                self.clear_queue();
                break;
            };
            match socket::send(self.fd, chunk, MSG_NOSIGNAL) {
                Ok(sent) if sent > 0 => {
                    self.head_sent = self.head_sent.saturating_add(sent);
                    self.queued_bytes = self.queued_bytes.saturating_sub(sent);
                    if self.head_sent >= len {
                        self.pop();
                    }
                    #[cfg(slop_fault_injection)]
                    if self.test.single_send {
                        return;
                    }
                }
                Err(Errno::EINTR) => {}
                Err(Errno::EAGAIN) => return,
                _ => {
                    self.connection_lost();
                    return;
                }
            }
        }
        if self.head().is_none() && self.dropped_bytes != 0 {
            // Report the loss now that the queue has room; it is sent like any record.
            let mut note = Text::<128>::new();
            put!(note, "journal: ", self.dropped_bytes, " bytes dropped while unavailable\n");
            if !note.truncated() {
                self.dropped_bytes = 0;
                self.record(b"slopinit", process::getpid(), b"err", note.as_bytes());
            }
        }
    }
}

// The functions below never panic: if the forwarder were already borrowed (which the
// code never does), they would do nothing.

/// Empties the queue and forgets the connection. Called once when PID 1 starts.
pub fn init() {
    let _ = FORWARDER.try_with(|forwarder| {
        forwarder.clear_queue();
        forwarder.dropped_bytes = 0;
        forwarder.connected = false;
    });
}

/// Queues one record of `service` output for the journal. `stream` is `out` or
/// `err`. Never blocks.
pub fn record(service: &[u8], pid: i32, stream: &[u8], data: &[u8]) {
    let _ = FORWARDER.try_with(|forwarder| forwarder.record(service, pid, stream, data));
}

/// Connects to sloplogd if necessary and sends as much of the queue as the socket
/// takes without blocking.
pub fn flush() {
    let _ = FORWARDER.try_with(|forwarder| forwarder.flush());
}

/// Writes one of PID 1's own messages to the console and queues it for the journal
/// as service `slopinit`.
pub fn log(message: &[u8]) {
    if message.is_empty() {
        return;
    }
    let _ = fd::write_all(fd::STDOUT, message);
    record(b"slopinit", process::getpid(), b"out", message);
}

/// Logs a message built from pieces (see `text::put!`) to the console and the
/// journal. Messages longer than 1023 bytes are cut.
macro_rules! slog {
    ($($piece:expr),+ $(,)?) => {{
        let mut message = $crate::text::Text::<1024>::new();
        $crate::text::put!(message, $($piece),+);
        $crate::logfwd::log(message.as_bytes());
    }};
}
pub(crate) use slog;

#[cfg(slop_fault_injection)]
pub fn test_set_send_limit(limit: usize) {
    let _ = FORWARDER.try_with(|forwarder| forwarder.test.send_limit = limit);
}

#[cfg(slop_fault_injection)]
pub fn test_set_single_send(enabled: bool) {
    let _ = FORWARDER.try_with(|forwarder| forwarder.test.single_send = enabled);
}

#[cfg(slop_fault_injection)]
pub fn test_fail_next_send() {
    let _ = FORWARDER.try_with(|forwarder| forwarder.test.fail_next_send = true);
}

#[cfg(slop_fault_injection)]
pub fn test_dropped() -> u64 {
    FORWARDER.try_with(|forwarder| forwarder.dropped_bytes).unwrap_or(0)
}
