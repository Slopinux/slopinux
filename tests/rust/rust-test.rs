//! Stage 8 #1 (D-065): a Rust program on the C sloplibc.
//!
//! With no argument it runs its checks, prints `rust-test: PASS` and exits 0, or names
//! each failed check and exits 1. As PID 1 (the `/init` of `run-test-rust`) it then
//! powers the VM off. Harmless on the host: it writes only to its standard streams.
//!
//! One argument selects a mode for `scripts/tests/rust-test.sh`:
//!
//! - `args ARG...`: print each argument after `argv[0]` on its own line;
//! - `panic`: panic with a message (exit by SIGABRT, one report line);
//! - `overflow`: an arithmetic overflow, which overflow checks turn into a panic;
//! - `oom`: an allocation `malloc` cannot satisfy, which `alloc` turns into a panic.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::boxed::Box;
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use core::hint::black_box;

use sloplibc::ffi;
use sloplibc::io::{self, Errno};
use sloplibc::{errln, outln};

sloplibc::entry!(rust_test);

fn rust_test(mut args: sloplibc::args::Args) -> i32 {
    let Some(program) = args.next() else {
        let _ = errln!("rust-test: no argv[0]");
        return 2;
    };
    if program.is_empty() {
        let _ = errln!("rust-test: empty argv[0]");
        return 2;
    }
    match args.next() {
        None => run_checks(),
        Some(b"args") => print_args(args),
        Some(b"panic") => panic!("deliberate panic {}", black_box(42)),
        Some(b"overflow") => {
            let sum = black_box(u8::MAX) + black_box(1u8);
            i32::from(sum)
        }
        Some(b"oom") => {
            // 64 TiB: more than the brk heap can ever grow.
            let huge: Vec<u8> = Vec::with_capacity(black_box(1usize << 46));
            i32::from(huge.capacity() == 0)
        }
        Some(_) => {
            let _ = errln!("usage: rust-test [args ARG... | panic | overflow | oom]");
            2
        }
    }
}

fn print_args(args: sloplibc::args::Args) -> i32 {
    for arg in args {
        // Arguments are bytes, not UTF-8: write them unchanged.
        if io::write_all(1, arg).and_then(|()| io::write_all(1, b"\n")).is_err() {
            return 1;
        }
    }
    0
}

mod abi;

/// A named check: true when it passed.
type Check = (&'static str, fn() -> bool);

/// Runs every check; returns the exit status.
fn run_checks() -> i32 {
    let checks: [Check; 16] = [
        ("Unix I/O and address lookup", abi::check_unix),
        ("public pthread and TLS teardown", abi::check_thread_cleanup),
        ("concurrent environment", abi::check_env),
        ("thread-specific Box destructor", abi::check_key),
        ("initial thread TLS", abi::check_tls),
        ("Rust worker with independent errno", abi::check_worker),
        ("C/Rust ABI", abi::check),
        ("guarded mapping", check_mapping),
        ("vector growth", check_vector),
        ("strings and formatting", check_format),
        ("boxed values", check_box),
        ("over-aligned allocation", check_over_aligned),
        ("over-aligned growth", check_over_aligned_growth),
        ("failed allocation is reported", check_try_reserve),
        ("errno from a failed write", check_errno),
        ("128-bit arithmetic", check_wide),
    ];
    let mut failed = 0;
    for (name, check) in checks {
        if !check() {
            failed += 1;
            let _ = outln!("rust-test: FAIL: {}", name);
        }
    }
    let status = if failed == 0 {
        outln!("rust-test: PASS ({} checks)", checks.len())
    } else {
        outln!("rust-test: FAIL ({} of {} checks)", failed, checks.len())
    };
    let status = i32::from(status.is_err() || failed != 0);
    // SAFETY: getpid takes no arguments.
    if unsafe { ffi::getpid() } == 1 {
        // PID 1 must not exit (the kernel would panic): power off instead.
        // SAFETY: reboot with a fixed command; on failure the error is printed.
        if unsafe { ffi::slop_reboot(ffi::SLOP_REBOOT_POWER_OFF) } != 0 {
            let _ = errln!("rust-test: reboot failed: errno {}", Errno::last().0);
        }
        loop {
            core::hint::spin_loop();
        }
    }
    status
}

fn check_vector() -> bool {
    let mut values: Vec<u64> = Vec::new();
    for i in 0..black_box(100_000u64) {
        values.push(i * 3);
    }
    let sum: u64 = values.iter().sum();
    values.truncate(10);
    values.shrink_to_fit();
    sum == 3 * (99_999 * 100_000 / 2) && values.len() == 10 && values[9] == 27
}

fn check_format() -> bool {
    let mut text = String::new();
    for word in ["slop", "inux"] {
        text.push_str(word);
    }
    let line = format!("{} x={} y={} z={:x} f={:.3}", text, 42, black_box(-7), 255, 1.5f64);
    line == "slopinux x=42 y=-7 z=ff f=1.500"
}

fn check_box() -> bool {
    let page = Box::new([0x5au8; 4096]);
    let total: u32 = page.iter().map(|b| u32::from(*b)).sum();
    total == 0x5a * 4096
}

#[repr(align(64))]
struct Line([u8; 64]);

#[repr(align(4096))]
struct Page([u8; 4096]);

fn check_over_aligned() -> bool {
    let mut ok = true;
    let mut lines = Vec::new();
    let mut pages = Vec::new();
    for i in 0..black_box(16u8) {
        let line = Box::new(Line([i; 64]));
        let page = Box::new(Page([i; 4096]));
        ok &= (&*line as *const Line as usize).is_multiple_of(64);
        ok &= (&*page as *const Page as usize).is_multiple_of(4096);
        lines.push(line);
        pages.push(page);
    }
    for (i, (line, page)) in lines.iter().zip(&pages).enumerate() {
        let i = u8::try_from(i).unwrap_or(0);
        ok &= line.0.iter().all(|b| *b == i) && page.0.iter().all(|b| *b == i);
    }
    ok
}

fn check_over_aligned_growth() -> bool {
    // Growing a vector of over-aligned elements goes through `realloc`'s copy path.
    let mut lines: Vec<Line> = Vec::with_capacity(1);
    for i in 0..black_box(200u8) {
        lines.push(Line([i; 64]));
        if !(lines.as_ptr() as usize).is_multiple_of(64) {
            return false;
        }
    }
    lines.iter().enumerate().all(|(i, line)| line.0[63] == u8::try_from(i).unwrap_or(0))
}

fn check_try_reserve() -> bool {
    let mut bytes: Vec<u8> = Vec::new();
    let failed = bytes.try_reserve(black_box(1usize << 46)).is_err();
    let mut lines: Vec<Line> = Vec::new();
    let failed_aligned = lines.try_reserve(black_box(1usize << 40)).is_err();
    failed && failed_aligned && bytes.try_reserve(16).is_ok()
}

fn check_errno() -> bool {
    io::write_all(black_box(-1), b"x") == Err(Errno(ffi::EBADF))
        && io::write_all(black_box(4321), b"x") == Err(Errno(ffi::EBADF))
}

fn check_mapping() -> bool {
    // SAFETY: the kernel supplies AT_PAGESZ at startup; the key is scalar.
    let page = unsafe { ffi::getauxval(ffi::AT_PAGESZ) } as usize;
    if page != 4096 {
        return false;
    }
    // SAFETY: anonymous private mapping, no fixed address or backing descriptor.
    let base = unsafe {
        ffi::mmap(
            core::ptr::null_mut(),
            2 * page,
            ffi::PROT_NONE,
            ffi::MAP_PRIVATE | ffi::MAP_ANONYMOUS,
            -1,
            0,
        )
    };
    if base == ffi::MAP_FAILED {
        return false;
    }
    // SAFETY: the mapping is ours. Only access the second page after granting
    // read/write permission, and release both pages even if mprotect fails.
    unsafe {
        let data = base.cast::<u8>().wrapping_add(page);
        let ok = !base.is_null()
            && ffi::mprotect(data.cast(), page, ffi::PROT_READ | ffi::PROT_WRITE) == 0
            && {
                data.write_volatile(0x5a);
                data.read_volatile() == 0x5a
            };
        ffi::munmap(base, 2 * page) == 0 && ok
    }
}

fn check_wide() -> bool {
    let a = black_box(0x1234_5678_9abc_def0_1122_3344_5566_7788u128);
    let b = black_box(0x1_0000_0001u128);
    let (q, r) = (a / b, a % b);
    q * b + r == a && r < b
}
