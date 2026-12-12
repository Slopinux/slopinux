//! Test-only CLI with process-kill/error checkpoints. Production spam always uses
//! no_fault and never interprets these environment variables.
//! `SPAM_TEST_HOLD=LABEL` holds the process at the first checkpoint named LABEL:
//! it prints `fault-hold: LABEL` and waits until one byte (or end of file) can be
//! read from stdin, so a test can run another process at exactly that point.
//! `SPAM_TEST_CONCURRENCY=N` (1 to 5) sets the number of parallel archive downloads.
//! `SPAM_TEST_HTTP_LIMITS=CONNECT,IDLE,TOTAL` (milliseconds) replaces the HTTP
//! per-attempt time limits (D-118), so slow and silent servers are tested in
//! seconds; a value a configuration file sets still replaces its limit (D-132).
//! `SPAM_TEST_HOSTS=FILE` resolves names from FILE instead of /etc/hosts (D-120),
//! so the host suite tests `https://` URLs with DNS names and certificates for
//! them on 127.0.0.1 without changing the host; `spam` always uses /etc/hosts.
//! `SPAM_TEST_SYSTEM_CONFIG=PATH` reads and writes PATH, owned by the caller, in
//! place of `/etc/spam/config.toml` (D-132), so host suites never touch `/etc`.
#![no_std]
#![no_main]
extern crate alloc;
use core::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use spam::fs::{self, Error, Result};
static STEP: AtomicUsize = AtomicUsize::new(0);
static HELD: AtomicBool = AtomicBool::new(false);
fn checkpoint(label: &str) -> Result<()> {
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
sloplibc::entry!(fault_main);
fn fault_main(args: sloplibc::args::Args) -> i32 {
    if let Some(text) = fs::environment("SPAM_TEST_HTTP_LIMITS") {
        let ms: alloc::vec::Vec<u32> = text.split(',').filter_map(|v| v.parse().ok()).collect();
        let limits = match ms[..] {
            [connect_ms, idle_ms, total_ms] => spam::http::Limits { connect_ms, idle_ms, total_ms },
            _ => {
                let _ = sloplibc::errln!("spam-fault: SPAM_TEST_HTTP_LIMITS needs CONNECT,IDLE,TOTAL");
                return 2;
            }
        };
        if limits.validate().is_err() {
            let _ = sloplibc::errln!("spam-fault: SPAM_TEST_HTTP_LIMITS out of range");
            return 2;
        }
        spam::repo_http::set_limits(limits);
    }
    if let Some(path) = fs::environment("SPAM_TEST_HOSTS") {
        match alloc::ffi::CString::new(path) {
            Ok(path) => spam::repo_http::set_hosts(path),
            Err(_) => {
                let _ = sloplibc::errln!("spam-fault: SPAM_TEST_HOSTS contains a NUL byte");
                return 2;
            }
        }
    }
    if let Some(path) = fs::environment("SPAM_TEST_SYSTEM_CONFIG") {
        if !path.starts_with('/') {
            let _ = sloplibc::errln!("spam-fault: SPAM_TEST_SYSTEM_CONFIG needs an absolute path");
            return 2;
        }
        spam::config::set_system_file(&path, fs::uid());
    }
    if let Some(text) = fs::environment("SPAM_TEST_CONCURRENCY") {
        match text.parse::<usize>() {
            Ok(n) if (1..=spam::repo_http::CONCURRENCY).contains(&n) => spam::repo_http::set_concurrency(n),
            _ => {
                let _ = sloplibc::errln!("spam-fault: SPAM_TEST_CONCURRENCY needs 1 to 5");
                return 2;
            }
        }
    }
    spam::cli::run(args, checkpoint)
}
