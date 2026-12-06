//! Stage 8 #10 (D-092): drives `spam::download::run` against the loopback fixture
//! server of scripts/tests/spam-http-test.py. Test tool only; it writes only the sink
//! files it is given (under the runner's scratch directory).
//!
//! Usage: spam-http-test [--concurrency N] [--connect MS] [--idle MS] [--total MS]
//!        [--hosts FILE] --job FILE MAX RESUME(0|1) COUNT URL... [--job ...]
//!
//! Prints one line per event and per result, then `fds BEFORE AFTER` (entries in
//! /proc/self/fd before the sinks are opened and after they are closed):
//!   event attempt JOB MIRROR URL | event redirect JOB URL
//!   event progress JOB DONE TOTAL|- | event failed JOB MIRROR ERROR
//!   result JOB ok SIZE MIRROR URL | result JOB fail MIRROR:ERROR,...
//! ERROR is the error code with a detail for statuses and protocol errors.
//! Exit status 0 when the run completed (whatever the results), 2 for usage errors.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::ffi::CString;
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::{errln, ffi, outln};
use spam::download::{self, Event, Job, Options};
use spam::http::{Error, Limits};
use spam::url::Url;

sloplibc::entry!(main_http);

fn describe(error: &Error) -> String {
    match error {
        Error::Status(code) => format!("status:{}", code),
        Error::Protocol(p) => format!("protocol:{:?}", p),
        Error::Connect(errno) | Error::Io(errno) | Error::Sink(errno) | Error::Local(errno) => {
            format!("{}:{}", error.code(), errno)
        }
        other => String::from(other.code()),
    }
}

fn count_fds() -> Option<usize> {
    let path = CString::new("/proc/self/fd").ok()?;
    // SAFETY: a NUL-terminated path; flags are constants.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, path.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC) };
    if fd < 0 {
        return None;
    }
    // SAFETY: fd is an open directory descriptor; the DIR takes ownership of it.
    let dir = unsafe { ffi::fdopendir(fd) };
    if dir.is_null() {
        // SAFETY: fdopendir failed, so fd is still ours to close.
        unsafe { ffi::close(fd) };
        return None;
    }
    let mut count = 0;
    loop {
        // SAFETY: dir is a valid open DIR.
        let entry = unsafe { ffi::readdir(dir) };
        if entry.is_null() {
            break;
        }
        // SAFETY: readdir returned a valid entry; d_name is NUL-terminated.
        let first = unsafe { (*entry).d_name[0] };
        if first != b'.' as i8 {
            count += 1;
        }
    }
    // SAFETY: dir is valid and closed once.
    unsafe { ffi::closedir(dir) };
    Some(count)
}

fn text(arg: Option<&'static [u8]>) -> Option<&'static str> {
    core::str::from_utf8(arg?).ok()
}

fn number(arg: Option<&'static [u8]>) -> Option<u64> {
    text(arg)?.parse().ok()
}

struct Spec {
    path: &'static str,
    max: u64,
    resume: bool,
    urls: Vec<Url>,
}

fn parse_args(mut args: sloplibc::args::Args) -> Result<(Options, Vec<Spec>), String> {
    let _ = args.next();
    let mut options = Options { concurrency: 1, limits: Limits::DEFAULT, hosts: None, resolv: None, dns_port: 0 };
    let mut specs = Vec::new();
    while let Some(arg) = args.next() {
        let bad = || format!("bad value for {}", String::from_utf8_lossy(arg));
        match arg {
            b"--concurrency" => options.concurrency = number(args.next()).ok_or_else(bad)? as usize,
            b"--connect" => options.limits.connect_ms = number(args.next()).ok_or_else(bad)? as u32,
            b"--idle" => options.limits.idle_ms = number(args.next()).ok_or_else(bad)? as u32,
            b"--total" => options.limits.total_ms = number(args.next()).ok_or_else(bad)? as u32,
            b"--hosts" => {
                let path = text(args.next()).ok_or_else(bad)?;
                options.hosts = Some(CString::new(path).map_err(|_| bad())?);
            }
            b"--job" => {
                let path = text(args.next()).ok_or_else(bad)?;
                let max = number(args.next()).ok_or_else(bad)?;
                let resume = number(args.next()).ok_or_else(bad)? != 0;
                let count = number(args.next()).ok_or_else(bad)?;
                let mut urls = Vec::new();
                for _ in 0..count {
                    let url = text(args.next()).ok_or_else(bad)?;
                    urls.push(Url::parse(url).map_err(|e| format!("{}: {}", url, e))?);
                }
                specs.push(Spec { path, max, resume, urls });
            }
            _ => return Err(bad()),
        }
    }
    Ok((options, specs))
}

fn main_http(args: sloplibc::args::Args) -> i32 {
    let (options, specs) = match parse_args(args) {
        Ok(parsed) => parsed,
        Err(message) => {
            let _ = errln!("spam-http-test: {}", message);
            return 2;
        }
    };
    let before = count_fds();
    let mut jobs = Vec::new();
    for spec in specs {
        let Ok(path) = CString::new(spec.path) else { return 2 };
        // SAFETY: a NUL-terminated path; the mode is passed for O_CREAT.
        let fd = unsafe {
            ffi::openat(ffi::AT_FDCWD, path.as_ptr(), ffi::O_WRONLY | ffi::O_CREAT | ffi::O_CLOEXEC, 0o600u32)
        };
        if fd < 0 {
            let _ = errln!("spam-http-test: cannot open {}: errno {}", spec.path, ffi::errno());
            return 2;
        }
        jobs.push(Job { urls: spec.urls, sink: fd, max_size: spec.max, resume: spec.resume });
    }
    let mut observer = |event: Event<'_>| {
        let _ = match event {
            Event::Attempt { job, mirror, url } => outln!("event attempt {} {} {}", job, mirror, url),
            Event::Redirect { job, url } => outln!("event redirect {} {}", job, url),
            Event::Progress { job, done, total } => match total {
                Some(total) => outln!("event progress {} {} {}", job, done, total),
                None => outln!("event progress {} {} -", job, done),
            },
            Event::MirrorFailed { job, mirror, error } => {
                outln!("event failed {} {} {}", job, mirror, describe(error))
            }
            Event::Finished { job } => outln!("event finished {}", job),
        };
    };
    let outcome = download::run(&jobs, &options, &mut observer);
    for job in &jobs {
        // SAFETY: each sink was opened above and is closed once.
        if unsafe { ffi::close(job.sink) } != 0 {
            let _ = errln!("spam-http-test: close failed");
        }
    }
    let after = count_fds();
    match outcome {
        Ok(results) => {
            for (i, result) in results.iter().enumerate() {
                let _ = match result {
                    Ok(s) => outln!("result {} ok {} {} {}", i, s.size, s.mirror, s.url),
                    Err(f) => {
                        let list: Vec<String> =
                            f.attempts.iter().map(|(m, e)| format!("{}:{}", m, describe(e))).collect();
                        outln!("result {} fail {}", i, list.join(","))
                    }
                };
            }
        }
        Err(error) => {
            let _ = outln!("run error {}", describe(&error));
        }
    }
    let _ = outln!("fds {} {}", before.unwrap_or(usize::MAX), after.unwrap_or(0));
    0
}
