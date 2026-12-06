//! Test-only .slpkg fixture/verify/extract driver. Extraction is relative to the
//! runner's scratch directory under build/, or to a disposable QEMU initramfs.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{ffi::CString, vec::Vec};
use sloplibc::{ffi, io::write_all};
use spam::package;
#[path = "package-fixture.rs"]
mod fixture;
sloplibc::entry!(package_main);
fn package_main(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    let Some(mode) = args.next() else {
        return 2;
    };
    if args.next().is_some() {
        return 2;
    }
    if mode == b"fixture" {
        return match package::build(fixture::METADATA, &fixture::entries(), &fixture::SEED) {
            Ok(v) => i32::from(write_all(1, &v).is_err()),
            Err(_) => 1,
        };
    }
    if mode != b"verify" && mode != b"extract" {
        return 2;
    }
    let mut input = Vec::new();
    let mut buf = [0u8; 8192];
    loop {
        // SAFETY: buf is writable for exactly buf.len() bytes.
        let n = unsafe { ffi::read(0, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return 1;
        }
        if n == 0 {
            break;
        }
        if input.len() + n as usize > 2 * 1024 * 1024 {
            return 1;
        }
        input.extend_from_slice(&buf[..n as usize]);
    }
    let verified = match package::verify(&input, &package::public_key(&fixture::SEED)) {
        Ok(v) => v,
        Err(_) => return 1,
    };
    if mode == b"verify" {
        return 0;
    }
    let dot = CString::new(".").unwrap();
    // SAFETY: fixed, terminated current directory path and read-only flags.
    let parent = unsafe {
        ffi::openat(
            ffi::AT_FDCWD,
            dot.as_ptr(),
            ffi::O_DIRECTORY | ffi::O_CLOEXEC,
        )
    };
    if parent < 0 {
        return 1;
    }
    let result = verified.extract_at(parent, "out");
    // SAFETY: parent is an owned open descriptor.
    let closed = unsafe { ffi::close(parent) };
    i32::from(result.is_err() || closed != 0)
}
