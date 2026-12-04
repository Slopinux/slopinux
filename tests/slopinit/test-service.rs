//! Test-only service process for the slopinit QEMU suite. The mode is selected by
//! argv[1]: hello, oneshot, flaky, sleeper, stubborn, orphan, chatter, flood, hang and
//! follow.

#![no_std]
#![no_main]

use sloplibc::fd;
use sloplibc::process;
use sloplibc::signal::{self, SigSet, SIGTERM, SIG_BLOCK};
use sloplibc::time::{self, Timespec};
use sloplibc::env;

sloplibc::entry!(main);

fn say(text: &[u8]) {
    let _ = fd::write(fd::STDOUT, text);
}

/// Sleeps for `seconds`, resuming after anything that interrupts the sleep.
fn sleep_seconds(seconds: u32) {
    let mut request = Timespec { tv_sec: i64::from(seconds), tv_nsec: 0 };
    while let Err((_, left)) = time::nanosleep(&request) {
        request = left;
    }
}

fn sleep_forever() -> ! {
    loop {
        sleep_seconds(3600);
    }
}

/// Writes 80 lines of 1022 bytes plus a newline, each starting with `prefix`: more
/// than a pipe holds, so PID 1 has to keep draining while the writer runs.
fn write_bulk(prefix: &[u8], fill: u8) {
    let mut line = [fill; 1023];
    line[1022] = b'\n';
    line[..prefix.len()].copy_from_slice(prefix);
    for _ in 0..80 {
        let _ = fd::write(fd::STDOUT, &line);
    }
}

fn main() -> i32 {
    let mode = env::arg(1).unwrap_or(b"");

    match mode {
        b"hello" => {
            say(b"hello: service output\n");
            0
        }
        b"oneshot" => {
            say(b"oneshot: done\n");
            0
        }
        b"chatter" => {
            write_bulk(b"chatter: ", b'C');
            say(b"chatter: done\n");
            sleep_forever()
        }
        b"flood" => {
            write_bulk(b"flood: ", b'F');
            0
        }
        b"flaky" => {
            say(b"flaky: attempt\n");
            process::_exit(1)
        }
        b"hang" => {
            say(b"hang: started\n");
            sleep_forever()
        }
        b"sleeper" => {
            say(b"sleeper: up\n");
            sleep_forever()
        }
        b"follow" => {
            say(b"follow: ready\n");
            sleep_forever()
        }
        b"stubborn" => {
            // Ignores SIGTERM by keeping it blocked: only SIGKILL stops this one.
            let mut set = SigSet::empty();
            let _ = set.add(SIGTERM);
            let _ = signal::sigprocmask(SIG_BLOCK, Some(&set));
            say(b"stubborn: up\n");
            sleep_forever()
        }
        b"orphan" => {
            // The child outlives its parent and is reaped by PID 1.
            if let Ok(0) = process::fork() {
                sleep_seconds(1);
                process::_exit(0);
            }
            say(b"orphan: parent exiting\n");
            0
        }
        _ => {
            say(b"test-service: unknown mode\n");
            2
        }
    }
}
