//! sloplog: journal query client (D-019). It asks sloplogd for a snapshot and, with
//! `-f`, polls for new records with `after=<last sequence>`.
//!
//! Each record is printed as `<local time> <service>[<pid>]: <payload>` (`]!:` for
//! standard error output); the payload's bytes are written unchanged and a newline is
//! added when the payload does not end with one.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;
use core::fmt::Write;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd};
use sloplibc::socket::{self, AF_UNIX, SOCK_CLOEXEC, SOCK_STREAM};
use sloplibc::time::{localtime, nanosleep, strftime, Timespec};
use sloplibc::bytes::Lossy;
use sloplibc::{env, eprintln, io, print, println};

// Shared with sloplogd and slopinit, each of which uses a different subset.
#[allow(dead_code)]
#[path = "../protocol.rs"]
mod protocol;

use protocol::{
    fields, parse_u32, parse_u64, socket_path, LineBuf, ENTRY_MAX, QUERY_NAME, QUERY_SOCKET,
    SOCKET_DIR, SOCKET_DIR_ENV,
};

sloplibc::entry!(main);

/// Longest response header line the client reads at once; a longer line is read in
/// pieces and fails as a malformed entry.
const LINE_MAX: usize = 512;
const REQUEST_MAX: usize = 512;
/// Pause between two queries in follow mode.
const FOLLOW_INTERVAL: Timespec = Timespec { tv_sec: 0, tv_nsec: 250_000_000 };

struct Options {
    service: Option<&'static [u8]>,
    tail: u32,
    follow: bool,
}

/// What the `END` line of a response said.
struct Summary {
    next_seq: u64,
    dropped: u64,
}

fn connect_query(path: Option<&[u8]>) -> Result<Fd, Errno> {
    let path = path.ok_or(Errno::ENAMETOOLONG)?;
    let fd = socket::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)?;
    if let Err(error) = socket::connect_unix(fd, path) {
        let _ = fd::close(fd);
        return Err(error);
    }
    Ok(fd)
}

/// Reads one line of at most `LINE_MAX - 1` bytes, without its newline, into `line`.
/// A longer line is returned in pieces. `None` on end of input or a read error.
fn read_line(fd: Fd, line: &mut [u8; LINE_MAX]) -> Option<usize> {
    let mut used = 0;
    while used + 1 < LINE_MAX {
        let mut byte = [0u8; 1];
        match fd::read(fd, &mut byte) {
            Ok(0) => return None,
            Ok(_) => {}
            Err(Errno::EINTR) => continue,
            Err(_) => return None,
        }
        if byte[0] == b'\n' {
            break;
        }
        line[used] = byte[0];
        used += 1;
    }
    Some(used)
}

/// Reads exactly `buf.len()` bytes. `None` if the input ends first or a read fails.
fn read_exact(fd: Fd, buf: &mut [u8]) -> Option<()> {
    let mut used = 0;
    while used < buf.len() {
        match fd::read(fd, &mut buf[used..]) {
            Ok(0) => return None,
            Ok(n) => used += n,
            Err(Errno::EINTR) => {}
            Err(_) => return None,
        }
    }
    Some(())
}

/// Writes raw bytes to standard output (buffered with the formatted output).
fn put(bytes: &[u8]) {
    let _ = io::stdout().write_all(bytes);
}

/// Room for a formatted local time; the result must leave a byte free, as it did in
/// a NUL-terminated buffer of 32 bytes.
const WHEN_MAX: usize = 31;

/// Formats `seconds` since the epoch as local `YYYY-MM-DD HH:MM:SS` into `out` and
/// returns its length. `None` if the time cannot be converted or does not fit.
fn local_time(seconds: i64, out: &mut [u8; WHEN_MAX]) -> Option<usize> {
    let tm = localtime(seconds).ok()?;
    strftime(out, b"%Y-%m-%d %H:%M:%S", &tm).filter(|&len| len != 0)
}

fn print_prefix(timestamp: u64, pid: i32, service: &[u8], stream: &[u8]) {
    let mut when = [0u8; WHEN_MAX];
    // The timestamp is in nanoseconds; u64::MAX / 10^9 always fits in an i64.
    let seconds = i64::try_from(timestamp / 1_000_000_000).unwrap_or(i64::MAX);
    match local_time(seconds, &mut when) {
        Some(len) => {
            put(&when[..len]);
            put(b" ");
        }
        None => print!("{} ", timestamp),
    }
    put(service);
    print!("[{}]{}: ", pid, if stream == b"err" { "!" } else { "" });
}

/// Sends one query and prints the records of the answer. Returns the `END` line's
/// values, or `None` after reporting an error. A missing or unparsable `END` field
/// leaves the caller's value (`next_seq` then falls back to `after`).
fn query_once(
    path: Option<&[u8]>,
    options: &Options,
    after: u64,
    summary: &mut Summary,
) -> Option<()> {
    let fd = match connect_query(path) {
        Ok(fd) => fd,
        Err(error) => {
            // The message names the default socket even when SLOPLOG_SOCKET_DIR
            // moved it.
            eprintln!("sloplog: cannot connect to {}: errno {}", Lossy(QUERY_SOCKET), error.raw());
            return None;
        }
    };
    let result = exchange(fd, options, after, summary);
    let _ = fd::close(fd);
    result
}

fn exchange(fd: Fd, options: &Options, after: u64, summary: &mut Summary) -> Option<()> {
    let mut request = LineBuf::<REQUEST_MAX>::new();
    request.push(b"QUERY ");
    if let Some(service) = options.service {
        request.push(b"service=");
        request.push(service);
        request.push(b" ");
    }
    let _ = writeln!(request, "tail={} after={}", options.tail, after);
    let sent = match request.get() {
        // An oversized request has no errno of its own.
        None => Err(Errno(0)),
        Some(text) => match fd::write(fd, text) {
            Ok(n) if n == text.len() => Ok(()),
            Ok(_) => Err(Errno(0)),
            Err(error) => Err(error),
        },
    };
    if let Err(error) = sent {
        eprintln!("sloplog: cannot send the query: errno {}", error.raw());
        return None;
    }

    let mut line = [0u8; LINE_MAX];
    let mut payload = [0u8; ENTRY_MAX];
    loop {
        let Some(len) = read_line(fd, &mut line) else {
            eprintln!("sloplog: malformed response");
            return None;
        };
        let mut fields = fields(&line[..len]);
        let tag = fields.next();
        if tag == Some(b"END".as_slice()) {
            if let Some(next) = fields.next() {
                summary.next_seq = parse_u64(next).unwrap_or(after);
            }
            if let Some(dropped) = fields.next().and_then(parse_u64) {
                summary.dropped = dropped;
            }
            return Some(());
        }
        let Some((seq, timestamp, pid, service, stream, payload_len)) = (|| {
            let seq = fields.next()?;
            let stamp = fields.next()?;
            let pid = fields.next()?;
            let service = fields.next()?;
            let stream = fields.next()?;
            let len = fields.next()?;
            if tag? != b"ENTRY" {
                return None;
            }
            let payload_len = usize::try_from(parse_u32(len)?).ok().filter(|&n| n <= ENTRY_MAX)?;
            Some((parse_u64(seq)?, parse_u64(stamp)?, parse_u32(pid)?, service, stream, payload_len))
        })() else {
            eprintln!("sloplog: malformed entry");
            return None;
        };
        if read_exact(fd, &mut payload[..payload_len]).is_none() {
            eprintln!("sloplog: truncated entry");
            return None;
        }
        // The pid is shown as a C int, as the journal stores it.
        print_prefix(timestamp, pid as i32, service, stream);
        let data = &payload[..payload_len];
        put(data);
        if data.last() != Some(&b'\n') {
            put(b"\n");
        }
        summary.next_seq = seq;
    }
}

fn usage() {
    println!("usage: sloplog [-u SERVICE] [-n COUNT] [-f]");
}

fn main() -> i32 {
    let mut options = Options { service: None, tail: 0, follow: false };
    let argc = env::argc();
    let mut i = 1;
    while i < argc {
        let arg = env::arg(i).unwrap_or_default();
        if arg == b"--help" {
            usage();
            return 0;
        }
        if arg == b"-f" {
            options.follow = true;
        } else if arg == b"-u" && i + 1 < argc {
            i += 1;
            options.service = env::arg(i);
        } else if arg == b"-n" && i + 1 < argc {
            i += 1;
            match env::arg(i).and_then(parse_u32) {
                Some(count) => options.tail = count,
                None => {
                    usage();
                    return 2;
                }
            }
        } else {
            usage();
            return 2;
        }
        i += 1;
    }
    if options.follow && options.tail == 0 {
        options.tail = 10;
    }

    let dir: Vec<u8> = env::get(SOCKET_DIR_ENV).unwrap_or_else(|| SOCKET_DIR.to_vec());
    let path = socket_path(&dir, QUERY_NAME);
    let mut after = 0u64;
    let mut summary = Summary { next_seq: 0, dropped: 0 };
    loop {
        let old_dropped = summary.dropped;
        if query_once(path.as_deref(), &options, after, &mut summary).is_none() {
            return 1;
        }
        if summary.dropped > old_dropped {
            eprintln!("sloplog: {} record(s) dropped by the ring", summary.dropped - old_dropped);
        } else if summary.dropped < old_dropped {
            eprintln!("sloplog: the journal was restarted");
        }
        if !options.follow {
            let _ = io::stdout().flush();
            return 0;
        }
        after = if summary.next_seq == 0 || summary.next_seq < after { 0 } else { summary.next_seq - 1 };
        options.tail = 0;
        let mut delay = FOLLOW_INTERVAL;
        while let Err((Errno::EINTR, left)) = nanosleep(&delay) {
            delay = left;
        }
    }
}
