//! Stage 8 #10 (D-092): drives `spam::download::run` against the loopback fixture
//! server of scripts/tests/spam-http-test.py. Test tool only; it writes only the sink
//! files it is given (under the runner's scratch directory).
//!
//! Usage: spam-http-test [--concurrency N] [--connect MS] [--idle MS] [--total MS]
//!        [--hosts FILE] [--resolv FILE] [--dns-port N] [--write-only] [--ca FILE]
//!        [--stop-after-failure] [--job-limit MS]
//!        --job FILE SPEC RESUME(0|1) COUNT URL... [--copies N] [--dup-of K] [--job ...]
//!
//! `--ca FILE` (Stage 8 #13 part 5, D-119): the PEM trust anchors for `https://`
//! (sloptls `TrustAnchors::from_pem`); without it `Options::anchors` is `None`.
//!
//! SPEC is `max:N` (Content::Bounded) or `sha256:HEX:SIZE` (Content::Known). Sinks are
//! opened read-write (`--write-only`: write-only). `--copies N` makes the preceding
//! job appear N times in total, sharing its sink (for the argument bounds).
//! `--dup-of K` gives the preceding job a duplicate of job K's descriptor (its FILE is
//! then ignored), for the shared-output-file check.
//!
//! Prints one line per event and per result, then `fds BEFORE AFTER PEAK` (entries in
//! /proc/self/fd before the sinks are opened, after they are closed, and the most
//! seen at any event during the run):
//!   event attempt JOB MIRROR URL | event redirect JOB URL
//!   event progress JOB DONE TOTAL|- | event failed JOB MIRROR ERROR
//!   event message JOB MIRROR TEXT (the error as a user sees it, after each failure)
//!   result JOB ok SIZE MIRROR URL | result JOB fail MIRROR:ERROR,...
//! ERROR is the error code with a detail for statuses, protocol and TLS errors
//! (`tls-certificate:KIND`, `tls:FAILURE`, for example `tls:PeerAlert(70)`).
//! Exit status 0 when the run completed (whatever the results), 2 for usage errors.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::ffi::CString;
use alloc::format;
use alloc::rc::Rc;
use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::{errln, ffi, outln};
use spam::download::{self, Content, Event, Job, Options};
use spam::http::{Error, Limits};
use spam::url::Url;
use sloptls::{TlsError, TrustAnchors};

sloplibc::entry!(main_http);

fn describe(error: &Error) -> String {
    match error {
        Error::Status(code) => format!("status:{}", code),
        Error::Protocol(p) => format!("protocol:{:?}", p),
        Error::Tls { error: TlsError::Certificate(e), .. } => format!("tls-certificate:{:?}", e.kind),
        Error::Tls { error: TlsError::Truncated, handshake: false } => String::from("tls-truncated"),
        Error::Tls { error, handshake } => {
            format!("tls:{:?}{}", error, if *handshake { ":handshake" } else { "" })
        }
        Error::TlsName(kind) => format!("tls-name:{:?}", kind),
        Error::Connect(errno) | Error::Io(errno) | Error::Sink(errno) | Error::Local(errno) => {
            format!("{}:{}", error.code(), errno)
        }
        Error::Invalid(what) => format!("invalid:{}", what.replace(' ', "-")),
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

/// The whole of a file of at most 4 MiB (the anchor file limit of sloptls).
fn read_file(path: &str) -> Option<Vec<u8>> {
    let path = CString::new(path).ok()?;
    // SAFETY: a NUL-terminated path; flags are constants (read-only: O_RDONLY is 0).
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, path.as_ptr(), ffi::O_CLOEXEC) };
    if fd < 0 {
        return None;
    }
    let mut data = Vec::new();
    let mut chunk = [0u8; 4096];
    let ok = loop {
        // SAFETY: `chunk` is writable for its length; fd is open.
        let n = unsafe { ffi::read(fd, chunk.as_mut_ptr().cast(), chunk.len()) };
        if n < 0 && ffi::errno() == ffi::EINTR {
            continue;
        }
        if n <= 0 {
            break n == 0;
        }
        data.extend_from_slice(&chunk[..n as usize]);
        if data.len() > 4 << 20 {
            break false;
        }
    };
    // SAFETY: fd was opened above and is closed once.
    unsafe { ffi::close(fd) };
    ok.then_some(data)
}

fn text(arg: Option<&'static [u8]>) -> Option<&'static str> {
    core::str::from_utf8(arg?).ok()
}

fn number(arg: Option<&'static [u8]>) -> Option<u64> {
    text(arg)?.parse().ok()
}

struct Spec {
    path: &'static str,
    content: Content,
    resume: bool,
    urls: Vec<Url>,
    copies: usize,
    dup_of: Option<usize>,
}

/// `F_DUPFD_CLOEXEC` (fcntl.h).
const F_DUPFD_CLOEXEC: i32 = 1030;

fn parse_content(text: &str) -> Option<Content> {
    if let Some(max) = text.strip_prefix("max:") {
        return Some(Content::Bounded { max_size: max.parse().ok()? });
    }
    let rest = text.strip_prefix("sha256:")?;
    let (hex, size) = rest.split_once(':')?;
    if hex.len() != 64 {
        return None;
    }
    let mut sha256 = [0u8; 32];
    for (i, byte) in sha256.iter_mut().enumerate() {
        *byte = u8::from_str_radix(hex.get(2 * i..2 * i + 2)?, 16).ok()?;
    }
    Some(Content::Known { size: size.parse().ok()?, sha256 })
}

fn parse_args(mut args: sloplibc::args::Args) -> Result<(Options, Vec<Spec>, bool), String> {
    let _ = args.next();
    let mut options =
        Options {
            concurrency: 1,
            limits: Limits::DEFAULT,
            hosts: None,
            resolv: None,
            dns_port: 0,
            stop_after_failure: false,
            job_limit_ms: None,
            anchors: None,
        };
    let mut specs: Vec<Spec> = Vec::new();
    let mut write_only = false;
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
            b"--resolv" => {
                let path = text(args.next()).ok_or_else(bad)?;
                options.resolv = Some(CString::new(path).map_err(|_| bad())?);
            }
            b"--dns-port" => options.dns_port = number(args.next()).ok_or_else(bad)? as u16,
            b"--write-only" => write_only = true,
            b"--ca" => {
                let path = text(args.next()).ok_or_else(bad)?;
                let pem = read_file(path).ok_or_else(|| format!("cannot read {}", path))?;
                let loaded = TrustAnchors::from_pem(&pem)
                    .map_err(|e| format!("{}: line {}: {}", path, e.line, e.kind.message()))?;
                // Certificates the file holds that cannot be anchors are shown, never
                // dropped silently (sloptls fix round 2).
                let (anchors, skipped) = loaded.into_parts();
                for s in &skipped {
                    let _ = errln!("{}:{}: certificate skipped: {}", path, s.line, s.kind.message());
                }
                options.anchors = Some(Rc::new(anchors));
            }
            b"--stop-after-failure" => options.stop_after_failure = true,
            b"--job-limit" => options.job_limit_ms = Some(number(args.next()).ok_or_else(bad)?),
            b"--copies" => {
                let n = number(args.next()).ok_or_else(bad)? as usize;
                specs.last_mut().ok_or_else(bad)?.copies = n;
            }
            b"--dup-of" => {
                let k = number(args.next()).ok_or_else(bad)? as usize;
                specs.last_mut().ok_or_else(bad)?.dup_of = Some(k);
            }
            b"--job" => {
                let path = text(args.next()).ok_or_else(bad)?;
                let content = text(args.next()).and_then(parse_content).ok_or_else(bad)?;
                let resume = number(args.next()).ok_or_else(bad)? != 0;
                let count = number(args.next()).ok_or_else(bad)?;
                let mut urls = Vec::new();
                for _ in 0..count {
                    let url = text(args.next()).ok_or_else(bad)?;
                    urls.push(Url::parse(url).map_err(|e| format!("{}: {}", url, e))?);
                }
                specs.push(Spec { path, content, resume, urls, copies: 1, dup_of: None });
            }
            _ => return Err(bad()),
        }
    }
    Ok((options, specs, write_only))
}

fn main_http(args: sloplibc::args::Args) -> i32 {
    let (options, specs, write_only) = match parse_args(args) {
        Ok(parsed) => parsed,
        Err(message) => {
            let _ = errln!("spam-http-test: {}", message);
            return 2;
        }
    };
    let before = count_fds();
    let mut jobs = Vec::new();
    let mut sinks = Vec::new();
    let access = if write_only { ffi::O_WRONLY } else { ffi::O_RDWR };
    for spec in specs {
        let Ok(path) = CString::new(spec.path) else { return 2 };
        let fd = match spec.dup_of.and_then(|k| sinks.get(k).copied()) {
            // SAFETY: duplicating an open descriptor of this program.
            Some(original) => unsafe { ffi::fcntl(original, F_DUPFD_CLOEXEC, 0) },
            // SAFETY: a NUL-terminated path; the mode is passed for O_CREAT.
            None => unsafe {
                ffi::openat(ffi::AT_FDCWD, path.as_ptr(), access | ffi::O_CREAT | ffi::O_CLOEXEC, 0o600u32)
            },
        };
        if fd < 0 {
            let _ = errln!("spam-http-test: cannot open {}: errno {}", spec.path, ffi::errno());
            return 2;
        }
        sinks.push(fd);
        for _ in 0..spec.copies.max(1) {
            jobs.push(Job { urls: spec.urls.clone(), sink: fd, content: spec.content, resume: spec.resume });
        }
    }
    let mut peak = 0;
    let mut observer = |event: Event<'_>| {
        // Sample the open descriptors while transfers hold their sockets.
        if matches!(event, Event::Progress { .. } | Event::Attempt { .. }) {
            peak = peak.max(count_fds().unwrap_or(0));
        }
        let _ = match event {
            Event::Attempt { job, mirror, url } => outln!("event attempt {} {} {}", job, mirror, url),
            Event::Redirect { job, url } => outln!("event redirect {} {}", job, url),
            Event::Progress { job, done, total } => match total {
                Some(total) => outln!("event progress {} {} {}", job, done, total),
                None => outln!("event progress {} {} -", job, done),
            },
            Event::MirrorFailed { job, mirror, error } => outln!("event failed {} {} {}", job, mirror, describe(error))
                .and_then(|_| outln!("event message {} {} {}", job, mirror, error)),
            Event::Finished { job } => outln!("event finished {}", job),
        };
    };
    let outcome = download::run(&jobs, &options, &mut observer);
    for &sink in &sinks {
        // SAFETY: each sink was opened above and is closed once.
        if unsafe { ffi::close(sink) } != 0 {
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
    let _ = outln!("fds {} {} {}", before.unwrap_or(usize::MAX), after.unwrap_or(0), peak);
    0
}
