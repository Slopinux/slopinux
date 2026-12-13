//! Stage 8 #13 part 5 (D-119): tests of HTTPS in SPAM's download library that need no
//! external server. Test tool only.
//!
//! Usage: spam-https-test unit
//!        spam-https-test fuzz SCRATCH-DIR [CASES] [SEED]
//!
//! `unit`: `spam::transport::TlsStream` over a fake socket against the scripted TLS
//! server (`https-transport-cases.rs`). `fuzz`: the real `spam::http::Transfer` over a
//! loopback TCP connection to the scripted server in this process, with random record
//! and TCP fragmentation, `recv` sizes, readiness order and false readiness reports
//! (`https-fuzz.rs`); it writes a hosts file and a sink under SCRATCH-DIR and listens on
//! 127.0.0.1 only. Prints `spam-https-test: PASS (...)` or a FAIL line per failure;
//! exit status 0 on success, 1 on failure, 2 for usage errors.

#![no_std]
#![no_main]

extern crate alloc;

use sloplibc::outln;

#[path = "https-server.rs"]
mod server;
#[path = "https-transport-cases.rs"]
mod transport_cases;
#[path = "https-fuzz.rs"]
mod fuzz;

sloplibc::entry!(main_https);

struct Checks {
    run: u32,
    failed: u32,
}

impl Checks {
    fn check(&mut self, ok: bool, what: &str) {
        self.run += 1;
        if !ok {
            self.failed += 1;
            let _ = outln!("spam-https-test: FAIL: {}", what);
        }
    }
}

fn number(arg: Option<&[u8]>, default: u64) -> Option<u64> {
    match arg {
        None => Some(default),
        Some(a) => {
            let text = core::str::from_utf8(a).ok()?;
            match text.strip_prefix("0x") {
                Some(hex) => u64::from_str_radix(hex, 16).ok(),
                None => text.parse().ok(),
            }
        }
    }
}

fn main_https(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    match args.next() {
        Some(b"unit") => {
            let mut c = Checks { run: 0, failed: 0 };
            transport_cases::run(&mut c);
            if c.failed == 0 {
                let _ = outln!("spam-https-test: PASS ({} checks)", c.run);
                0
            } else {
                let _ = outln!("spam-https-test: FAIL ({} of {} checks failed)", c.failed, c.run);
                1
            }
        }
        Some(b"fuzz") => {
            let Some(scratch) = args.next().and_then(|a| core::str::from_utf8(a).ok()) else {
                let _ = outln!("usage: spam-https-test fuzz SCRATCH-DIR [CASES] [SEED]");
                return 2;
            };
            let (Some(cases), Some(seed)) = (number(args.next(), 400), number(args.next(), 0x5119)) else {
                let _ = outln!("spam-https-test: bad CASES or SEED");
                return 2;
            };
            match fuzz::run(scratch, cases, seed) {
                Ok(summary) => {
                    let _ = outln!("spam-https-test: PASS (fuzz: {})", summary);
                    0
                }
                Err(failure) => {
                    let _ = outln!("spam-https-test: FAIL: fuzz: {}", failure);
                    1
                }
            }
        }
        _ => {
            let _ = outln!("usage: spam-https-test unit | fuzz SCRATCH-DIR [CASES] [SEED]");
            2
        }
    }
}
