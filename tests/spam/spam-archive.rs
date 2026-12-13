//! Test-only driver for the source-archive reader and the patch applier (D-129),
//! used by scripts/tests/spam-archive-test.py. It works only in its current
//! directory, which the runner sets to a scratch directory under build/.
//!
//!   spam-archive unpack tar|gz LEAF TIME < archive   unpack into ./LEAF
//!   spam-archive check < archive.tar                 parse and validate only;
//!                                                    prints `entries: N`
//!   spam-archive patch TIME < patch                  apply to the tree at .
//!
//! Prints `error: <Debug of the error>` and exits 1 on a refusal; exits 0 on success.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, vec::Vec};
use sloplibc::{ffi, outln};
use spam::{patch_apply, tar};
sloplibc::entry!(archive_main);

fn read_stdin(max: usize) -> Option<Vec<u8>> {
    let mut input = Vec::new();
    let mut buf = [0u8; 65536];
    loop {
        // SAFETY: buf is writable for exactly buf.len() bytes.
        let n = unsafe { ffi::read(0, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return None;
        }
        if n == 0 {
            return Some(input);
        }
        if n as usize > max - input.len() {
            return None;
        }
        input.extend_from_slice(&buf[..n as usize]);
    }
}

fn number(arg: &[u8]) -> Option<u64> {
    core::str::from_utf8(arg).ok()?.parse().ok()
}

fn archive_main(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    let rest: Vec<&[u8]> = args.collect();
    let dot = CString::new(".").unwrap_or_default();
    // SAFETY: fixed, terminated current directory path and read-only flags.
    let cwd = unsafe { ffi::openat(ffi::AT_FDCWD, dot.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC) };
    if cwd < 0 {
        return 2;
    }
    let printed = match rest.as_slice() {
        [b"unpack", kind, leaf, time] => {
            let compression = match *kind {
                b"tar" => tar::Compression::None,
                b"gz" => tar::Compression::Gzip,
                _ => return 2,
            };
            let (Ok(leaf), Some(time)) = (core::str::from_utf8(leaf), number(time)) else {
                return 2;
            };
            let Some(input) = read_stdin(tar::MAX_ARCHIVE + 1) else {
                return 2;
            };
            match tar::unpack(&input, compression, cwd, leaf, time) {
                Ok(()) => return 0,
                Err(e) => outln!("error: {:?}", e),
            }
        }
        [b"check"] => {
            let Some(input) = read_stdin(tar::MAX_ARCHIVE + 1) else {
                return 2;
            };
            match tar::Archive::parse(&input) {
                Ok(archive) => {
                    return if outln!("entries: {}", archive.entries().len()).is_err() { 2 } else { 0 };
                }
                Err(e) => outln!("error: {:?}", e),
            }
        }
        [b"patch", time] => {
            let Some(time) = number(time) else {
                return 2;
            };
            let Some(input) = read_stdin(spam::patch::MAX_PATCH + 1) else {
                return 2;
            };
            match patch_apply::apply(cwd, &input, time) {
                Ok(()) => return 0,
                Err(e) => outln!("error: {:?}", e),
            }
        }
        _ => return 2,
    };
    if printed.is_err() {
        2
    } else {
        1
    }
}
