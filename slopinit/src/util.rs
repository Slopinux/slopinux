//! Small helpers shared by slopinit's modules: clocks, whole-file reads, number and
//! name validation, and `mkdir -p`.

use sloplibc::errno::{Errno, Result};
use sloplibc::fd::{self, O_CLOEXEC, O_RDONLY};
use sloplibc::fs;
use sloplibc::time::{self, Timespec, CLOCK_MONOTONIC, CLOCK_REALTIME};

use crate::text::{Sink, Text};

/// Monotonic milliseconds for deadlines and restart timers. 0 if the clock cannot be
/// read.
pub fn now_ms() -> u64 {
    match time::clock_gettime(CLOCK_MONOTONIC) {
        Ok(ts) => {
            let seconds = u64::try_from(ts.tv_sec).unwrap_or(0);
            let nanos = u64::try_from(ts.tv_nsec).unwrap_or(0);
            seconds.saturating_mul(1000).saturating_add(nanos / 1_000_000)
        }
        Err(_) => 0,
    }
}

/// Wall-clock nanoseconds for journal timestamps. 0 if the clock cannot be read.
pub fn realtime_ns() -> u64 {
    match time::clock_gettime(CLOCK_REALTIME) {
        Ok(ts) => {
            let seconds = u64::try_from(ts.tv_sec).unwrap_or(0);
            let nanos = u64::try_from(ts.tv_nsec).unwrap_or(0);
            seconds.saturating_mul(1_000_000_000).saturating_add(nanos)
        }
        Err(_) => 0,
    }
}

/// Sleeps for `ms` milliseconds, resuming after a signal.
pub fn sleep_ms(ms: u32) {
    let mut request =
        Timespec { tv_sec: i64::from(ms / 1000), tv_nsec: i64::from(ms % 1000) * 1_000_000 };
    while let Err((Errno::EINTR, left)) = time::nanosleep(&request) {
        request = left;
    }
}

/// Reads a whole file into `buf` and returns its length. One byte of `buf` is kept
/// free (the file may hold at most `buf.len() - 1` bytes); a longer file fails with
/// `E2BIG` instead of being cut silently.
pub fn read_file(path: &[u8], buf: &mut [u8]) -> Result<usize> {
    let limit = match buf.len().checked_sub(1) {
        Some(limit) => limit,
        None => return Err(Errno::EINVAL),
    };
    let file = fd::open(path, O_RDONLY | O_CLOEXEC, 0)?;
    let mut used = 0usize;
    let mut result = Ok(());
    while used < limit {
        let Some(space) = buf.get_mut(used..limit) else { break };
        match fd::read(file, space) {
            Ok(0) => break,
            Ok(n) => used = used.saturating_add(n).min(limit),
            Err(Errno::EINTR) => {}
            Err(error) => {
                result = Err(error);
                break;
            }
        }
    }
    if result.is_ok() && used == limit {
        // The buffer is full: anything more means the file does not fit.
        let mut extra = [0u8; 1];
        loop {
            match fd::read(file, &mut extra) {
                Ok(0) => break,
                Ok(_) => {
                    result = Err(Errno::E2BIG);
                    break;
                }
                Err(Errno::EINTR) => {}
                Err(error) => {
                    result = Err(error);
                    break;
                }
            }
        }
    }
    let _ = fd::close(file);
    result.map(|()| used)
}

/// Parses unsigned decimal digits. `None` for an empty string, a byte that is not a
/// digit or a value that does not fit in 32 bits.
pub fn parse_uint(text: &[u8]) -> Option<u32> {
    if text.is_empty() {
        return None;
    }
    let mut number: u32 = 0;
    for &byte in text {
        if !byte.is_ascii_digit() {
            return None;
        }
        number = number.checked_mul(10)?.checked_add(u32::from(byte.wrapping_sub(b'0')))?;
    }
    Some(number)
}

/// Service names are 1..=63 bytes of `[A-Za-z0-9_-]`.
pub fn valid_name(name: &[u8]) -> bool {
    !name.is_empty()
        && name.len() < 64
        && name.iter().all(|&c| c.is_ascii_alphanumeric() || c == b'_' || c == b'-')
}

/// Creates the absolute directory `path` and its parents with mode 0755; a
/// directory that already exists is fine. A path that is not absolute fails with
/// `EINVAL` and one of 256 bytes or more with `ENAMETOOLONG`.
pub fn mkdir_p(path: &[u8]) -> Result<()> {
    if path.first() != Some(&b'/') {
        return Err(Errno::EINVAL);
    }
    if path.len() >= 256 {
        return Err(Errno::ENAMETOOLONG);
    }
    // Every prefix that ends just before a slash, then the whole path.
    for end in 1..=path.len() {
        if end < path.len() && path.get(end) != Some(&b'/') {
            continue;
        }
        let mut prefix = Text::<256>::new();
        prefix.put(path.get(..end).unwrap_or(&[]));
        match fs::mkdir(prefix.as_bytes(), 0o755) {
            Ok(()) | Err(Errno::EEXIST) => {}
            Err(error) => return Err(error),
        }
    }
    Ok(())
}
