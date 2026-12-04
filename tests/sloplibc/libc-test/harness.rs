//! Shared by every libc-test module.

use core::fmt::{self, Write};
use core::sync::atomic::{AtomicBool, AtomicU32, Ordering};

use sloplibc::{fd, heap, Errno, Result};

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

/// True when `result` is the error `errno`.
pub fn is_err<T>(result: Result<T>, errno: Errno) -> bool {
    matches!(result, Err(error) if error == errno)
}

/// A failure message that carries values. It is formatted into a fixed buffer
/// (longer text is cut) and written with `write(2)`, like [`fail`].
struct Message {
    buf: [u8; 256],
    len: usize,
}

impl Write for Message {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let take = s.len().min(self.buf.len() - self.len);
        self.buf[self.len..self.len + take].copy_from_slice(&s.as_bytes()[..take]);
        self.len += take;
        Ok(())
    }
}

/// [`fail`] with a formatted message: `fail_fmt(format_args!("step {}", n))`.
pub fn fail_fmt(what: fmt::Arguments<'_>) {
    let mut message = Message { buf: [0; 256], len: 0 };
    let _ = message.write_fmt(what);
    FAILURES.fetch_add(1, Ordering::Relaxed);
    let _ = fd::write_all(fd::STDERR, b"libc-test: FAIL: ");
    let _ = fd::write_all(fd::STDERR, &message.buf[..message.len]);
    let _ = fd::write_all(fd::STDERR, b"\n");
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

/// The blocks [`exhaust_heap`] took, chained through their first word.
pub struct HeapHog(*mut u8);

/// Takes every block the allocator can still hand out, from 1 MiB down to `smallest`
/// bytes (at least 16), so that the next allocation of that size or more fails. Only
/// useful under the low RLIMIT_AS run; elsewhere it would take all memory.
pub fn exhaust_heap(smallest: usize) -> HeapHog {
    let mut chain: *mut u8 = core::ptr::null_mut();
    let mut size = 1024 * 1024;

    while size >= smallest.max(16) {
        loop {
            // SAFETY: malloc returns null or `size` writable, 16-byte aligned bytes,
            // which is room for the link to the previous block.
            unsafe {
                let p = heap::malloc(size);
                if p.is_null() {
                    break;
                }
                p.cast::<*mut u8>().write(chain);
                chain = p;
            }
        }
        size /= 2;
    }
    HeapHog(chain)
}

/// Gives the blocks of [`exhaust_heap`] back.
pub fn release_heap(hog: HeapHog) {
    let mut chain = hog.0;

    while !chain.is_null() {
        // SAFETY: every block on the chain came from malloc, is still live and holds
        // the link to the next one in its first word.
        unsafe {
            let next = chain.cast::<*mut u8>().read();
            heap::free(chain);
            chain = next;
        }
    }
}
