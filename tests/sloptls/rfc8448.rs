//! RFC 8448's example handshakes (sections 3 and 5) for the sloptls tests: the values
//! extracted mechanically from the RFC text into `rfc8448-trace.rs`, looked up by
//! section, step and label (Stage 8 #13 part 4, D-117).

use alloc::vec::Vec;

use crate::support::unhex;

#[path = "rfc8448-trace.rs"]
pub mod trace;

/// A value of the RFC 8448 trace by section, step and label. A value the extraction
/// does not have is reported as a failure and comes back as one byte 0xee, which
/// equals nothing the checks compare it with.
pub fn tv(section: &[trace::Value], step: &str, label: &str) -> Vec<u8> {
    for v in section {
        if v.1 == step && v.2 == label {
            return unhex(v.3);
        }
    }
    sloplibc::errln!("FAIL: RFC 8448 value missing: {} / {}", step, label).ok();
    alloc::vec![0xee]
}
