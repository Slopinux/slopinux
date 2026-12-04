//! dmesg: read the kernel ring buffer through syslog(2) (Stage 4 #5).

use sloplibc::io;
use sloplibc::sys::{self, KLOG_ACTION_READ_ALL, KLOG_ACTION_READ_CLEAR, KLOG_ACTION_SIZE_BUFFER};

use crate::common::{error, out, perror, usage};
use crate::fileops::zeroed;
use crate::Args;

/// Where a log line's text starts: after a `<N>` priority marker, if it has one.
fn text_start(line: &[u8]) -> usize {
    if line.first() != Some(&b'<') {
        return 0;
    }
    let digits = line[1..].iter().take_while(|c| c.is_ascii_digit()).count();
    let marker = 1 + digits;
    if digits > 0 && line.get(marker) == Some(&b'>') {
        marker + 1
    } else {
        0
    }
}

pub fn dmesg(args: Args) -> i32 {
    let mut clear = false;
    for &arg in &args[1..] {
        if arg == b"-c" {
            clear = true;
        } else {
            return usage(b"[-c]");
        }
    }
    let size = match sys::klogctl(KLOG_ACTION_SIZE_BUFFER, None, 0) {
        Ok(size) => size,
        Err(e) => {
            perror(b"klogctl", e);
            return 1;
        }
    };
    if size == 0 {
        return 0;
    }
    let Some(mut buffer) = zeroed(size) else {
        error(&[b"out of memory"]);
        return 1;
    };
    let action = if clear { KLOG_ACTION_READ_CLEAR } else { KLOG_ACTION_READ_ALL };
    let length = match sys::klogctl(action, Some(&mut buffer), 0) {
        Ok(length) => length.min(buffer.len()),
        Err(e) => {
            perror(b"klogctl", e);
            return 1;
        }
    };
    // Each line without its priority marker; a last line without a newline stays
    // without one.
    let log = &buffer[..length];
    let mut start = 0;
    while start < log.len() {
        let end = log[start..]
            .iter()
            .position(|&c| c == b'\n')
            .map_or(log.len(), |offset| start + offset);
        let line = &log[start..end];
        let text = &line[text_start(line)..];
        if !text.is_empty() && out(text).is_err() {
            error(&[b"write error"]);
            return 1;
        }
        if end < log.len() && out(b"\n").is_err() {
            error(&[b"write error"]);
            return 1;
        }
        start = end + 1;
    }
    if io::stdout().flush().is_err() {
        error(&[b"write error"]);
        return 1;
    }
    0
}
