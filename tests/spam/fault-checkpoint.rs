//! The fault checkpoint shared by the test-only CLIs (`spam-fault`, and
//! `spam-build-fixture` for D-133). Production spam always uses no_fault and never
//! interprets these environment variables.
//! `SPAM_TEST_HOLD=LABEL` holds the process at the first checkpoint named LABEL:
//! it prints `fault-hold: LABEL` and waits until one byte (or end of file) can be
//! read from stdin, so a test can run another process at exactly that point.
//! `SPAM_TEST_STEP=N` fails the Nth checkpoint, or with `SPAM_TEST_KILL=1` kills
//! the process there.
use core::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use spam::fs::{self, Error, Result};
static STEP: AtomicUsize = AtomicUsize::new(0);
static HELD: AtomicBool = AtomicBool::new(false);
pub fn checkpoint(label: &str) -> Result<()> {
    let number = STEP.fetch_add(1, Ordering::Relaxed) + 1;
    sloplibc::errln!("fault-step: {} {}", number, label).map_err(|e| Error::Io(e.0))?;
    if fs::environment("SPAM_TEST_HOLD").as_deref() == Some(label) && !HELD.swap(true, Ordering::Relaxed) {
        sloplibc::errln!("fault-hold: {}", label).map_err(|e| Error::Io(e.0))?;
        let mut byte = 0u8;
        loop {
            // SAFETY: one writable byte; stdin is the test's pipe.
            let n = unsafe { sloplibc::ffi::read(0, (&mut byte as *mut u8).cast(), 1) };
            if n >= 0 {
                break;
            }
            if sloplibc::ffi::errno() != sloplibc::ffi::EINTR {
                return Err(Error::Io(sloplibc::ffi::errno()));
            }
        }
    }
    if fs::environment("SPAM_TEST_STEP").and_then(|s| s.parse::<usize>().ok()) == Some(number) {
        if fs::environment("SPAM_TEST_KILL").as_deref() == Some("1") {
            // SAFETY: this test process signals only itself, never a foreign PID.
            let pid = unsafe { sloplibc::ffi::getpid() };
            // SAFETY: pid is this process; SIGKILL is the fixed test action.
            if unsafe { sloplibc::ffi::kill(pid, 9) } != 0 {
                return Err(Error::Io(sloplibc::ffi::errno()));
            }
            loop {
                core::hint::spin_loop();
            }
        }
        return Err(Error::Invalid("injected transaction failure"));
    }
    Ok(())
}
