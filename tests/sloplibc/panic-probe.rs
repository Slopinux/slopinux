//! Panic probes (Stage 2 criterion 5a, D-040).
//!
//! Every Slopinux program is built with overflow checks on and `panic = "abort"`, and
//! sloplibc's panic handler prints one line, `sloplibc: panic at FILE:LINE:COL:
//! MESSAGE`, on standard error and ends the process with SIGABRT (status 134). Each
//! mode below commits one kind of error that Rust checks at run time; "none" must
//! pass. scripts/tests/panic-probe-test.sh checks the status, the exact location and
//! message, and that buffered output was not flushed.
//!
//! "library" panics inside sloplibc itself (a nested borrow of the environment), so it
//! shows that the library's own checks reach the same handler. "nested" panics while
//! the first panic message is being formatted, which must still end the process
//! instead of looping. Operands go through `black_box` so the compiler cannot decide
//! the outcome at build time.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;
use core::fmt;
use core::hint::black_box;

use sloplibc::{env, fd, print};

sloplibc::entry!(main);

struct Exploding;

impl fmt::Display for Exploding {
    fn fmt(&self, _: &mut fmt::Formatter<'_>) -> fmt::Result {
        panic!("second panic while formatting the first");
    }
}

fn probe(mode: &[u8]) -> i64 {
    let small = [1i64, 2, 3, 4];
    match mode {
        b"add" => i64::from(black_box(i32::MAX) + black_box(1)),
        b"sub" => i64::from(black_box(0u32) - black_box(1)),
        b"mul" => black_box(i64::MAX) * black_box(2),
        b"neg" => i64::from(-black_box(i32::MIN)),
        b"shift" => i64::from(black_box(1u32) << black_box(40)),
        b"divide" => black_box(1i64) / black_box(0),
        b"remainder" => black_box(i64::MIN) % black_box(-1),
        b"bounds" => small[black_box(4)],
        b"slice" => small[1..black_box(9)].iter().sum(),
        b"unwrap" => black_box(None::<i64>).unwrap(),
        b"explicit" => panic!("explicit panic {}", black_box(7)),
        b"alloc" => {
            // A valid layout far beyond the user address space: the allocator
            // refuses it, and an infallible allocation turns that into a panic.
            let mut huge: Vec<u8> = Vec::with_capacity(black_box(1usize << 62));
            huge.push(1);
            i64::from(black_box(&huge)[0])
        }
        b"library" => {
            let mut count = 0;
            // Changing the environment while it is being walked is refused by the
            // borrow check of sloplibc's process-wide state.
            env::for_each(|_| {
                count += 1;
                let _ = env::set(b"SLOP_PANIC_PROBE", b"x", true);
            });
            count
        }
        b"nested" => panic!("first panic: {}", Exploding),
        _ => -2,
    }
}

fn main() -> i32 {
    let Some(mode) = env::arg(1) else {
        return 2;
    };
    if mode == b"none" {
        return if fd::write_all(fd::STDOUT, b"panic-probe: PASS\n").is_ok() { 0 } else { 1 };
    }
    // Left in the buffer: a panic must not flush it.
    print!("[unflushed]");
    match probe(mode) {
        -2 => 2,
        value => i32::from(black_box(value) == 12345),
    }
}
