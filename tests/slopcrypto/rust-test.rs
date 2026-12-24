//! The Rust declarations of slopcrypto against slopcrypto.h (D-263): the actual C and Rust
//! layouts, not a copy of the expected numbers, and a hash through the declared functions.
//! rust-abi.c is the C half. slopcrypto-test has the vectors of every function.
#![no_std]
#![no_main]

use core::mem::{align_of, offset_of, size_of, MaybeUninit};
use slopcrypto::Sha256Ctx;
use sloplibc::outln;

extern "C" {
    fn rust_abi_value(index: usize) -> usize;
}

fn layout() -> bool {
    let rust = [
        size_of::<Sha256Ctx>(),
        align_of::<Sha256Ctx>(),
        offset_of!(Sha256Ctx, state),
        offset_of!(Sha256Ctx, bit_length),
        offset_of!(Sha256Ctx, block),
        offset_of!(Sha256Ctx, used),
    ];
    for (index, value) in rust.into_iter().enumerate() {
        // SAFETY: the C probe checks the index and never takes a pointer.
        let c = unsafe { rust_abi_value(index) };
        if c != value {
            let _ = outln!("Sha256Ctx value {}: C={} Rust={}", index, c, value);
            return false;
        }
    }
    // SAFETY: a past-the-end query returns the sentinel, never reads past the table.
    unsafe { rust_abi_value(rust.len()) == usize::MAX }
}

/// SHA-256 of "abc" (FIPS 180-4 example), in two parts and at once.
fn hash() -> bool {
    const ABC: [u8; 32] = [
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22,
        0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00,
        0x15, 0xad,
    ];
    let (mut parts, mut whole) = ([0u8; 32], [0u8; 32]);
    let mut ctx = MaybeUninit::<Sha256Ctx>::uninit();
    // SAFETY: init writes the whole context before the others use it; every length is that of
    // the buffer beside it, and each digest has 32 bytes.
    unsafe {
        slopcrypto::slop_sha256_init(ctx.as_mut_ptr());
        slopcrypto::slop_sha256_update(ctx.as_mut_ptr(), b"a".as_ptr().cast(), 1);
        slopcrypto::slop_sha256_update(ctx.as_mut_ptr(), b"bc".as_ptr().cast(), 2);
        slopcrypto::slop_sha256_final(ctx.as_mut_ptr(), parts.as_mut_ptr());
        slopcrypto::slop_sha256(b"abc".as_ptr().cast(), 3, whole.as_mut_ptr());
    }
    parts == ABC && whole == ABC
}

fn run(_args: sloplibc::args::Args) -> i32 {
    for (name, passed) in [("layout", layout()), ("hash", hash())] {
        if !passed {
            let _ = outln!("slopcrypto-rust-test: FAIL: {}", name);
            return 1;
        }
    }
    let _ = outln!("slopcrypto-rust-test: PASS");
    0
}

sloplibc::entry!(run);
