//! The sloplibc test program.
//!
//! Runs on the build host under a controlled environment (scripts/tests/libc-test.sh)
//! and as PID 1 inside QEMU (`make run-test-libc`, D-012). Each module tests one area
//! of sloplibc and reports through [`harness::expect`]. File tests create files in the
//! current directory, which the host script points at a fresh directory under build/.
//! As PID 1 the program prints "libc-test: PASS" and powers the VM off.

#![no_std]
#![no_main]

extern crate alloc;

mod harness;

mod ctype;
mod env;
mod files;
mod filesystem;
mod float;
mod math;
mod mtrans;
mod printf;
mod process;
mod signals;
mod sockets;
mod startup;
mod stdio;
mod strings;
mod time;

use sloplibc::{fd, io, process as proc, sys};

sloplibc::entry!(main);

fn main() -> i32 {
    // The kernel runs the initramfs /init as PID 1 with argv[0] exactly "/init".
    // Requiring both keeps the power-off path deliberate.
    let is_init = proc::getpid() == 1 && sloplibc::env::arg(0) == Some(b"/init".as_slice());
    harness::set_mode(is_init);

    // Host-only modes selected by argv[1] (termination, stream ordering); a mode
    // that applies never returns.
    if !is_init {
        if let Some(status) = startup::host_mode() {
            return status;
        }
    }

    startup::run();
    strings::run();
    ctype::run();
    files::run();
    process::run();
    signals::run();
    sockets::run();
    filesystem::run();
    math::run();
    mtrans::run();
    time::run();
    printf::run();
    float::run();
    // Last: in the run with a memory limit these exhaust the heap, and afterwards the
    // debug allocator re-checks every freed byte on each call, which would make the
    // allocation-heavy tests above take minutes.
    env::run();
    stdio::run();
    if !is_init {
        stdio::run_std_streams();
    }

    if harness::failures() != 0 {
        if is_init {
            let _ = io::flush_all();
            let _ = sys::reboot(sys::REBOOT_POWER_OFF);
        }
        return 1;
    }

    let _ = fd::write_all(fd::STDOUT, b"libc-test: PASS\n");
    if is_init {
        let _ = io::flush_all();
        return if sys::reboot(sys::REBOOT_POWER_OFF).is_err() { 1 } else { 0 };
    }
    // Left in the buffer on purpose: the runtime must flush it after main returns,
    // and the script checks that stdout ends with it.
    sloplibc::print!("libc-test: exit-flush");
    0
}
