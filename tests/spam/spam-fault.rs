//! Test-only CLI with process-kill/error checkpoints. Production spam always uses
//! no_fault and never interprets these environment variables.
#![no_std]
#![no_main]
use core::sync::atomic::{AtomicUsize, Ordering};
use spam::fs::{self, Error, Result};
static STEP: AtomicUsize = AtomicUsize::new(0);
fn checkpoint(label: &str) -> Result<()> {
    let number = STEP.fetch_add(1, Ordering::Relaxed) + 1;
    sloplibc::errln!("fault-step: {} {}", number, label).map_err(|e| Error::Io(e.0))?;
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
sloplibc::entry!(fault_main);
fn fault_main(args: sloplibc::args::Args) -> i32 {
    spam::cli::run(args, checkpoint)
}
