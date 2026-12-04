//! Host unit test for ps's exit race (PR #17 review): a process that exits after its
//! /proc/PID/stat was opened but before it was read must be skipped (`Gone`), not
//! reported as an error. The race is created deterministically: open the child's
//! stat file, kill and reap the child, then read. Only this test's own child is
//! signalled.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::fd;
use sloplibc::io::Stream;
use sloplibc::process::{self, Pid};
use sloplibc::signal::SIGKILL;
use sloplibc::{eprintln, println};

// The test uses only part of these modules.
#[allow(dead_code)]
#[path = "../../slopbox/src/common.rs"]
mod common;
#[allow(dead_code)]
#[path = "../../slopbox/src/proc.rs"]
mod proc;

use proc::{parse_process_stream, Outcome};

sloplibc::entry!(main);

struct Checks {
    failures: u32,
}

impl Checks {
    fn check(&mut self, ok: bool, what: &str) {
        if !ok {
            eprintln!("slopbox-ps-race-test: FAIL: {}", what);
            self.failures += 1;
        }
    }
}

fn stat_path(pid: Pid) -> Vec<u8> {
    common::Line::new().d(format_args!("/proc/{}/stat", pid)).0
}

fn main() -> i32 {
    let mut checks = Checks { failures: 0 };
    let me = process::getpid();

    // A live process parses normally.
    let path = stat_path(me);
    match Stream::open(&path, b"rb") {
        Ok(input) => {
            let outcome = parse_process_stream(input, &path, me as u32);
            let process = match outcome {
                Outcome::Read(process) => Some(process),
                _ => None,
            };
            checks.check(process.is_some(), "a live process is read");
            checks.check(process.is_some_and(|p| p.pid == me), "the pid is filled in");
        }
        Err(_) => checks.check(false, "open own stat"),
    }

    // The child blocks reading a pipe that is never written.
    let Ok([read_end, write_end]) = fd::pipe() else {
        eprintln!("slopbox-ps-race-test: FAIL: pipe");
        return 1;
    };
    let child = match process::fork() {
        Ok(child) => child,
        Err(_) => {
            eprintln!("slopbox-ps-race-test: FAIL: fork");
            return 1;
        }
    };
    if child == 0 {
        let mut byte = [0u8; 1];
        if fd::close(write_end).is_err() || fd::read(read_end, &mut byte).is_err() {
            process::_exit(1);
        }
        process::_exit(0);
    }
    checks.check(fd::close(read_end).is_ok(), "close the read end");

    let path = stat_path(child);
    let input = Stream::open(&path, b"rb");
    checks.check(input.is_ok(), "open the child's stat");
    checks.check(process::kill(child, SIGKILL).is_ok(), "kill the child");
    checks.check(
        matches!(process::waitpid(child, 0), Ok((pid, _)) if pid == child),
        "reap the child",
    );
    checks.check(fd::close(write_end).is_ok(), "close the write end");
    if let Ok(input) = input {
        checks.check(
            matches!(parse_process_stream(input, &path, child as u32), Outcome::Gone),
            "a process that exited after the open is skipped, not an error",
        );
    }

    if checks.failures != 0 {
        println!("slopbox-ps-race-test: FAIL ({} checks)", checks.failures);
        return 1;
    }
    println!("slopbox-ps-race-test: PASS (7 checks)");
    0
}
