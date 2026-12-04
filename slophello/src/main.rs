//! slophello: the first Slopinux program (Stage 1).
//!
//! Run normally it prints the Slopinux banner to stdout and exits 0. With `--fail` it
//! prints the same banner and exits 1, which proves exit-code handling. When the
//! kernel runs it as PID 1 from the initramfs it powers the machine off after
//! printing.

#![no_std]
#![no_main]

use sloplibc::{env, fd, process, sys};

sloplibc::entry!(main);

const BANNER: &[u8] = b"Slopinux slophello: boot ok\n";

fn main() -> i32 {
    let status = if env::arg(1) == Some(b"--fail".as_slice()) { 1 } else { 0 };

    if fd::write(fd::STDOUT, BANNER) != Ok(BANNER.len()) {
        return 1;
    }

    if process::getpid() == 1 && sys::reboot(sys::REBOOT_POWER_OFF).is_err() {
        return 1;
    }
    status
}
