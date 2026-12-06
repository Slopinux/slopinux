//! Build-time oracle probe: gzip encoder/decoder over stdin/stdout (2 MiB input
//! and output limits). Harmless on the host. Used only by the codec test runner.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::vec::Vec;
use sloplibc::{errln, ffi};
sloplibc::entry!(codec_main);
fn codec_main(mut args: sloplibc::args::Args) -> i32 {
    let _ = args.next();
    let Some(mode) = args.next() else {
        return 2;
    };
    if args.next().is_some() || ![&b"encode"[..], b"decode"].contains(&mode) {
        return 2;
    }
    let mut data = Vec::new();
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
        if data.len() + n as usize > 2 * 1024 * 1024 {
            return 1;
        }
        data.extend_from_slice(&buf[..n as usize]);
    }
    let output = if mode == b"encode" {
        spam::gzip::encode(&data)
    } else {
        match spam::gzip::decode(&data, 2 * 1024 * 1024) {
            Ok(v) => v,
            Err(e) => {
                if errln!("gzip: {:?}", e).is_err() {
                    return 1;
                }
                return 1;
            }
        }
    };
    i32::from(sloplibc::io::write_all(1, &output).is_err())
}
