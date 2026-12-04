//! Panic probe: every class of run-time fault ends the process (D-017, D-047).
//!
//! Built with the production flags and linked against the production sloplibc, like
//! every Slopinux program. Overflow checks are on in production builds, so arithmetic
//! overflow, a shift by too much, division by zero, an index out of bounds, `unwrap` on
//! `None`, a failed allocation and a double borrow of process state all panic, and the
//! sloplibc panic handler reports the location on standard error and raises SIGABRT.
//! `scripts/tests/panic-probe-test.sh` runs one mode per fault class and checks the
//! status, the one-line report and that buffered standard output is not flushed.
//!
//! Usage: panic-probe MODE. `none` exits 0. Every other mode first leaves text in the
//! standard output buffer (no newline, so nothing flushes it) and then performs exactly
//! one fault on the line marked `// fault: MODE`, which the test compares with the
//! reported location. Operands go through `black_box`, so the optimiser can neither
//! fold the operation nor prove it overflows and drop it.
//!
//! Two modes differ. `library` panics inside sloplibc itself (the environment is
//! changed while it is being walked), which shows that the library's own checks reach
//! the same handler. `nested` panics again while the message of the first panic is
//! being formatted: the handler must report that and still end the process.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;
use core::fmt;
use core::hint::black_box;

use sloplibc::global::Global;
use sloplibc::{env, eprintln, print};

sloplibc::entry!(main);

static STATE: Global<u32> = Global::new(0);

/// A value whose formatting panics.
struct Exploding;

impl fmt::Display for Exploding {
    fn fmt(&self, _: &mut fmt::Formatter<'_>) -> fmt::Result {
        panic!("second panic while formatting the first"); // fault: nested
    }
}

/// Makes a result observable, so that computing it cannot be skipped.
fn keep<T>(value: T) -> i32 {
    black_box(value);
    1
}

fn fault(mode: &[u8]) -> Option<i32> {
    let small = [1u8, 2, 3, 4];
    let status = match mode {
        b"add-signed" => keep(black_box(i32::MAX) + black_box(1)), // fault: add-signed
        b"sub-signed" => keep(black_box(i32::MIN) - black_box(1)), // fault: sub-signed
        b"mul-signed" => keep(black_box(i64::MAX) * black_box(2)), // fault: mul-signed
        b"add-unsigned" => keep(black_box(u64::MAX) + black_box(1)), // fault: add-unsigned
        b"sub-unsigned" => keep(black_box(0usize) - black_box(1)), // fault: sub-unsigned
        b"mul-unsigned" => keep(black_box(u32::MAX) * black_box(3)), // fault: mul-unsigned
        b"neg" => keep(-black_box(i32::MIN)), // fault: neg
        b"shl" => keep(black_box(1u32) << black_box(32u32)), // fault: shl
        b"shr" => keep(black_box(1i64) >> black_box(64u32)), // fault: shr
        b"div-zero" => keep(black_box(1u32) / black_box(0)), // fault: div-zero
        b"rem-zero" => keep(black_box(1i32) % black_box(0)), // fault: rem-zero
        b"div-overflow" => keep(black_box(i64::MIN) / black_box(-1)), // fault: div-overflow
        b"index" => keep(small[black_box(4usize)]), // fault: index
        b"slice" => keep(small[1..black_box(9usize)].len()), // fault: slice
        b"unwrap-none" => keep(black_box(None::<u32>).unwrap()), // fault: unwrap-none
        b"panic" => panic!("panic-probe: explicit panic"), // fault: panic
        b"alloc" => {
            // A valid layout (at most isize::MAX bytes) that no heap can satisfy, through
            // an allocation that cannot report failure.
            let size = black_box(isize::MAX as usize - 4095);
            let buffer: Vec<u8> = Vec::with_capacity(size); // fault: alloc
            keep(buffer)
        }
        b"refcell" => {
            let _held = STATE.borrow_mut();
            STATE.with(|value| keep(*value)) // fault: refcell
        }
        b"library" => {
            let mut count = 0u32;
            // sloplibc's borrow check of its process-wide state refuses a change of
            // the environment while it is being walked.
            env::for_each(|_| {
                count += 1;
                let _ = env::set(b"SLOP_PANIC_PROBE", b"x", true);
            });
            keep(count)
        }
        b"nested" => panic!("first panic: {}", Exploding),
        _ => return None,
    };
    Some(status)
}

fn main() -> i32 {
    let Some(mode) = env::arg(1) else {
        eprintln!("usage: panic-probe MODE");
        return 2;
    };
    // Left in the stdout buffer: a normal exit flushes it, an abort must not.
    print!("panic-probe: buffered output");
    if mode == b"none" {
        return 0;
    }
    match fault(mode) {
        // The fault did not end the process: the check is missing.
        Some(_) => 1,
        None => {
            eprintln!("panic-probe: unknown mode");
            2
        }
    }
}
