//! Allocator scaling through Rust's global allocator (D-121).
//!
//! `malloc-scale-rust N` builds N package-metadata-like entries the way a parser of a
//! repository index does: a temporary line per entry, the entry's strings (grown with
//! `push_str`, so through `realloc`), a small vector of dependency names, and one
//! vector of all entries grown by doubling. Everything stays live until the end, then
//! it is checked and dropped. All of it goes through `sloplibc::heap` to `malloc`,
//! `realloc` and `free`.
//!
//! The program is linked against sloplibc's allocator built with the test-only
//! instrumentation (-DSLOP_MALLOC_TEST=1) and prints how many block headers, list
//! nodes and class words the allocator examined, in total and at most in one call;
//! `scripts/tests/malloc-test.sh` bounds both at 1,024 to 131,072 entries. Harmless on the host: it only
//! computes and writes to its standard streams.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::{errln, outln};

extern "C" {
    /// The allocator's count of examined headers (malloc.c, SLOP_MALLOC_TEST only).
    static mut slop_malloc_test_visits: core::ffi::c_ulong;
    /// The most headers any single allocator call examined (same build).
    static mut slop_malloc_test_call_max: core::ffi::c_ulong;
}

struct Entry {
    name: String,
    version: String,
    summary: String,
    depends: Vec<String>,
    digest: [u8; 32],
}

sloplibc::entry!(malloc_scale);

fn visits() -> u64 {
    // SAFETY: the program is single-threaded and the allocator only writes this
    // counter inside its own calls; it is read through a raw pointer, no reference.
    unsafe { core::ptr::addr_of!(slop_malloc_test_visits).read_volatile() }
}

fn max_call() -> u64 {
    // SAFETY: as in `visits`.
    unsafe { core::ptr::addr_of!(slop_malloc_test_call_max).read_volatile() }
}

fn parse(arg: &[u8]) -> Option<usize> {
    let mut n: usize = 0;
    if arg.is_empty() {
        return None;
    }
    for &b in arg {
        if !b.is_ascii_digit() {
            return None;
        }
        n = n.checked_mul(10)?.checked_add(usize::from(b - b'0'))?;
    }
    Some(n)
}

fn build(i: usize) -> Entry {
    // The line a parser would read and then drop.
    let line = format!("pkg-{i} 1.{}.{} {:08x}", i % 7, i % 13, i.wrapping_mul(2654435761));
    let name = format!("pkg-{i}");
    let version = format!("1.{}.{}", i % 7, i % 13);
    let mut summary = String::new();
    for _ in 0..(i % 5 + 1) {
        summary.push_str("a package summary ");
    }
    let depends = (0..i % 4).map(|d| format!("dep-{}", (i + d) % 977)).collect();
    let mut digest = [0u8; 32];
    for (k, byte) in digest.iter_mut().enumerate() {
        *byte = (i.wrapping_add(k) & 0xff) as u8;
    }
    drop(line);
    Entry { name, version, summary, depends, digest }
}

fn intact(i: usize, e: &Entry) -> bool {
    e.name == format!("pkg-{i}")
        && e.version == format!("1.{}.{}", i % 7, i % 13)
        && e.summary.len() == 18 * (i % 5 + 1)
        && e.depends.len() == i % 4
        && e.depends.iter().enumerate().all(|(d, s)| *s == format!("dep-{}", (i + d) % 977))
        && e.digest.iter().enumerate().all(|(k, &b)| b == (i.wrapping_add(k) & 0xff) as u8)
}

fn malloc_scale(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    let (Some(n), None) = (args.next().and_then(parse), args.next()) else {
        let _ = errln!("usage: malloc-scale-rust ENTRIES");
        return 2;
    };
    let before = visits();
    let mut entries: Vec<Entry> = Vec::new();
    for i in 0..n {
        entries.push(build(i));
    }
    let ok = entries.iter().enumerate().all(|(i, e)| intact(i, e));
    drop(entries);
    let used = visits() - before;
    let printed = outln!(
        "malloc-scale-rust: entries={} visits={} maxcall={} {}",
        n,
        used,
        max_call(),
        if ok { "ok" } else { "FAILED" }
    );
    i32::from(!ok || printed.is_err())
}
