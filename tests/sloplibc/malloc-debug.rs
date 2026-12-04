//! Allocator debug-mode probes (D-013).
//!
//! Built against the debug sloplibc (`--cfg slop_malloc_debug`). "normal" must
//! succeed; every other mode corrupts the heap in one way (a canary, the alignment
//! slack, a double free, a write after free, a realloc after free) and must be stopped
//! by the allocator with a diagnostic and status 134 (scripts/tests/malloc-debug-test.sh).
//!
//! The probes misuse raw `heap` pointers on purpose. Every access stays inside memory
//! the allocator owns (a block's guard canaries or a freed payload), so it reaches
//! the arena, and volatile accesses keep the compiler from removing it.

#![no_std]
#![no_main]

use core::ptr;

use sloplibc::{env, fd, heap};

sloplibc::entry!(main);

/// Writes `value` to `p + offset`, a byte the allocator owns.
///
/// # Safety
///
/// `p + offset` must lie inside the heap arena.
unsafe fn poke(p: *mut u8, offset: usize, value: u8) {
    // SAFETY: the caller guarantees the byte is inside the arena.
    unsafe { ptr::write_volatile(p.add(offset), value) }
}

fn run(mode: &[u8]) -> i32 {
    // SAFETY: every pointer passed to free or realloc came from this allocator; the
    // deliberate out-of-bounds and after-free accesses stay inside the arena (a
    // block's canaries or its poisoned payload), which is exactly what the debug
    // allocator inspects.
    unsafe {
        match mode {
            b"normal" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                ptr::write_bytes(p, 0x5a, 32);
                heap::free(p);
                let q = heap::realloc(heap::malloc(20), 100);
                if q.is_null() {
                    return 1;
                }
                ptr::write_bytes(q, 0x11, 100);
                heap::free(q);
                if fd::write_all(fd::STDOUT, b"malloc-debug: PASS\n").is_err() {
                    return 1;
                }
                0
            }
            b"overflow" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                poke(p, 32, 1); // first byte of the trailing canary
                heap::free(p);
                0
            }
            b"underflow" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                ptr::write_volatile(p.sub(1), 1); // last byte of the leading canary
                heap::free(p);
                0
            }
            b"slack" => {
                let p = heap::malloc(20);
                if p.is_null() {
                    return 1;
                }
                poke(p, 20, 0); // the alignment slack must be guarded
                heap::free(p);
                0
            }
            b"slack15" => {
                let p = heap::malloc(17);
                if p.is_null() {
                    return 1;
                }
                for i in 0..32 {
                    poke(p, i, b'x'); // 15 bytes past the requested size
                }
                heap::free(p);
                0
            }
            b"realloc-freed" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                heap::free(p);
                let q = heap::realloc(p, 32); // must abort, not hand out the freed block
                heap::free(q);
                0
            }
            b"realloc-overflow" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                poke(p, 40, 1);
                let q = heap::realloc(p, 64); // the canary is checked before growing
                heap::free(q);
                0
            }
            b"double" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                heap::free(p);
                heap::free(p);
                0
            }
            b"uaf" => {
                let p = heap::malloc(32);
                if p.is_null() {
                    return 1;
                }
                heap::free(p);
                poke(p, 0, 1); // write to freed memory
                let q = heap::malloc(32);
                if q.is_null() {
                    return 1;
                }
                heap::free(q);
                0
            }
            _ => 2,
        }
    }
}

fn main() -> i32 {
    match env::arg(1) {
        Some(mode) => run(mode),
        None => 2,
    }
}
