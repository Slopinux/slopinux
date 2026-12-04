//! date: print the current time, in local time or UTC, with an optional strftime
//! format (Stage 4, D-021).

use sloplibc::time;

use crate::common::{error, outln, perror, usage};
use crate::Args;

/// Longest output, in bytes.
const OUTPUT_MAX: usize = 511;

pub fn date(args: Args) -> i32 {
    let mut utc = false;
    let mut format: &[u8] = b"%Y-%m-%d %H:%M:%S %Z";
    for &arg in &args[1..] {
        if arg == b"-u" {
            utc = true;
        } else if arg.first() == Some(&b'+') {
            format = &arg[1..];
        } else {
            return usage(b"[-u] [+FORMAT]");
        }
    }
    let now = match time::time() {
        Ok(now) => now,
        Err(e) => {
            perror(b"time", e);
            return 1;
        }
    };
    let tm = if utc { time::gmtime(now) } else { time::localtime(now) };
    let Ok(tm) = tm else {
        error(&[b"cannot convert the current time"]);
        return 1;
    };
    let mut buffer = [0u8; OUTPUT_MAX];
    // An empty result fails like one that does not fit: strftime reports both as 0.
    let length = match time::strftime(&mut buffer, format, &tm) {
        Some(length) if length != 0 => length,
        _ => return 1,
    };
    let text = &buffer[..length];
    // The result is printed as a C string: up to its first NUL byte.
    let text = match text.iter().position(|&c| c == 0) {
        Some(nul) => &text[..nul],
        None => text,
    };
    let _ = outln(text);
    0
}
