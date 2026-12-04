//! Known-bad audit case: a Rust program with the standard library, linked statically
//! (`-C target-feature=+crt-static`) by the host C compiler driver. That pulls in the
//! host's startup objects, libc.a and libgcc, and the toolchain's std, libc and
//! panic_unwind libraries. The ELF audit must reject it.

use std::hint::black_box;

fn main() {
    // A 128-bit division, so that a compiler helper is needed as well.
    let quotient = black_box(1u128) / black_box(3u128);
    std::process::exit(i32::from(quotient != 0));
}
