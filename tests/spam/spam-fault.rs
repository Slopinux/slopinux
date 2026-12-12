//! Test-only CLI with process-kill/error checkpoints (see fault-checkpoint.rs).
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
#[path = "fault-checkpoint.rs"]
mod fault_checkpoint;
use fault_checkpoint::checkpoint;
use spam::fs;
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
