//! Shared by every libc-test module.

// Until every module is ported from C, some of these have no caller yet.
#![allow(dead_code)]

use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use sloplibc::fd;

static FAILURES: AtomicU32 = AtomicU32::new(0);
static IS_INIT: AtomicBool = AtomicBool::new(false);
static MALLOC_LIMITED: AtomicBool = AtomicBool::new(false);

/// Records a failed check and reports it on standard error, without going through
/// the stream layer under test.
pub fn fail(what: &str) {
    FAILURES.fetch_add(1, Ordering::Relaxed);
    let _ = fd::write_all(fd::STDERR, b"libc-test: FAIL: ");
    let _ = fd::write_all(fd::STDERR, what.as_bytes());
    let _ = fd::write_all(fd::STDERR, b"\n");
}

/// The check every test is made of: `what` names the property that must hold.
pub fn expect(condition: bool, what: &str) {
    if !condition {
        fail(what);
    }
}

pub fn failures() -> u32 {
    FAILURES.load(Ordering::Relaxed)
}

pub fn set_mode(is_init: bool) {
    IS_INIT.store(is_init, Ordering::Relaxed);
    let limited = !is_init && sloplibc::env::get(b"SLOP_TEST_MALLOC_LIMIT").as_deref() == Some(b"1");
    MALLOC_LIMITED.store(limited, Ordering::Relaxed);
}

/// True when running as /init in QEMU (D-012): host-only checks are skipped.
pub fn is_init() -> bool {
    IS_INIT.load(Ordering::Relaxed)
}

/// True in the host run under a low RLIMIT_AS (SLOP_TEST_MALLOC_LIMIT=1).
pub fn malloc_limited() -> bool {
    MALLOC_LIMITED.load(Ordering::Relaxed)
}
