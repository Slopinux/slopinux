//! Host unit test for slopbox's rm path guard. Keeping this out of the shell suite
//! means a guard regression cannot make the test delete the host root.

#![no_std]
#![no_main]

use sloplibc::bytes::Lossy;
use sloplibc::{eprintln, println};

#[path = "../../slopbox/src/guard.rs"]
mod guard;

sloplibc::entry!(main);

const CASES: &[(&[u8], bool)] = &[
    (b"/", false),
    (b"//", false),
    (b"///", false),
    (b"/.", false),
    (b"/./", false),
    (b".", false),
    (b"./", false),
    (b"..", false),
    (b"../", false),
    (b"foo/..", false),
    (b"foo/../", false),
    (b"foo/.", false),
    (b"foo/./", false),
    (b"./foo", true),
    (b"foo", true),
    (b"foo//", true),
    (b"foo//bar", true),
    (b"foo/bar/", true),
];

fn main() -> i32 {
    let mut failures = 0;
    for &(path, allowed) in CASES {
        let result = guard::removal_allowed(path);
        if result != allowed {
            eprintln!(
                "slopbox-guard-test: FAIL: '{}' was {}, expected {}",
                Lossy(path),
                if result { "allowed" } else { "refused" },
                if allowed { "allowed" } else { "refused" }
            );
            failures += 1;
        }
    }
    if failures != 0 {
        println!("slopbox-guard-test: FAIL ({} path checks)", failures);
        return 1;
    }
    println!("slopbox-guard-test: PASS ({} path checks)", CASES.len());
    0
}
