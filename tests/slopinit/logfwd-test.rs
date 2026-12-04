//! Host regression test for the journal forwarder's partial-record drop path.
//! A fake server (scripts/tests/logfwd-test.py) accepts one 8-byte send and closes;
//! the next send fails after a partial record, and the forwarder must count the unsent
//! tail (Stage 3 #9). Built with `--cfg slop_fault_injection`, which compiles the
//! forwarder's test hooks in.

#![no_std]
#![no_main]

use sloplibc::println;
use sloplibc::process;

// slopinit's own modules. The test uses only part of them: not PID 1's console
// logging (`log`, `slog!`) and only some of the helpers.
#[allow(dead_code, unused_macros, unused_imports)]
#[path = "../../slopinit/src/logfwd.rs"]
mod logfwd;
#[allow(dead_code)]
#[path = "../../slopinit/src/text.rs"]
mod text;
#[allow(dead_code)]
#[path = "../../slopinit/src/util.rs"]
mod util;

sloplibc::entry!(main);

fn main() -> i32 {
    const PAYLOAD: &[u8] = b"0123456789abcdef";

    logfwd::init();
    logfwd::test_set_send_limit(8);
    logfwd::test_set_single_send(true);
    logfwd::record(b"partial", process::getpid(), b"out", PAYLOAD);
    logfwd::flush();
    util::sleep_ms(50);
    logfwd::test_fail_next_send();
    logfwd::flush();
    let dropped = logfwd::test_dropped();
    logfwd::test_set_single_send(false);
    for _ in 0..6 {
        logfwd::flush();
        util::sleep_ms(50);
    }
    println!("dropped={dropped}");
    if dropped != 0 {
        0
    } else {
        1
    }
}
