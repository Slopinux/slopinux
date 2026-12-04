//! Regression case for the ELF audit (review finding on PR #1): readelf prints the size
//! of large symbols in hex (0x30d40 for this 200000-byte array). The audit must still
//! parse the line and report this defined host-runtime symbol.

use std::hint::black_box;

// The name imitates the C library's internal symbols on purpose.
#[allow(non_upper_case_globals)]
#[no_mangle]
pub static __libc_huge: [u8; 200000] = [0; 200000];

fn main() {
    std::process::exit(i32::from(black_box(&__libc_huge)[0]));
}
