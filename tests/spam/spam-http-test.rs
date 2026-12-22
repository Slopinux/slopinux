//! Stage 8 #10 (D-092): drives `spam::download::run` against the loopback fixture
//! server of scripts/tests/spam-http-test.py. Test tool only; it writes only the sink
//! files it is given (under the runner's scratch directory).
//!
//! Usage: spam-http-test [--concurrency N] [--connect MS] [--idle MS] [--total MS]
//!        [--hosts FILE] [--resolv FILE] [--dns-port N] [--write-only] [--ca FILE]
//!        [--stop-after-failure] [--job-limit MS] [--repo-batch]
//!        --job FILE SPEC RESUME(0|1) COUNT URL... [--copies N] [--dup-of K] [--limit MS|none]
//!        [--job ...]
//!
//! `--ca FILE` (Stage 8 #13 part 5, D-119): the PEM trust anchors for `https://`
//! (sloptls `TrustAnchors::from_pem`); without it `Options::anchors` is `None`.
//!
//! SPEC is `max:N` (Content::Bounded) or `sha256:HEX:SIZE` (Content::Known). Sinks are
//! opened read-write (`--write-only`: write-only). `--copies N` makes the preceding
//! job appear N times in total, sharing its sink (for the argument bounds).
//! `--dup-of K` gives the preceding job a duplicate of job K's descriptor (its FILE is
//! then ignored), for the shared-output-file check. `--limit` gives the preceding
//! job its own overall limit instead of `--job-limit` (`none`: no overall limit).
//!
//! `--repo-batch` downloads the jobs with `spam::repo_http::download_all` instead,
//! as SPAM downloads a batch of archives: the given limits become that module's
//! per-attempt limits and it chooses each file's overall limit. Only
//! `--concurrency`, `--connect`, `--idle`, `--total` and each job's SPEC and URLs
//! are used: the FILEs and RESUME (it downloads into in-memory files) and
//! `--hosts`, `--resolv`, `--dns-port`, `--write-only`, `--stop-after-failure`,
//! `--job-limit`, `--copies` and `--dup-of` are ignored (that module always uses
//! the system resolver files, stops after a failure and sets the limits itself).
//!
//! Prints one line per event and per result, then `fds BEFORE AFTER PEAK` (entries in
//! /proc/self/fd before the sinks are opened, after they are closed, and the most
//! seen at any event during the run):
//!   event attempt JOB MIRROR URL | event redirect JOB URL
//!   event progress JOB DONE TOTAL|- | event failed JOB MIRROR ERROR
//!   event message JOB MIRROR TEXT (the error as a user sees it, after each failure)
//!   event finished JOB MS (milliseconds since the run started)
//!   result JOB ok SIZE MIRROR URL | result JOB fail MIRROR:ERROR,...
//!   (`--repo-batch`: result JOB ok SIZE MIRROR | result JOB fail DESCRIPTION)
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
use spam::repo_http::Request;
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
    /// `--limit`: `Some(None)` for `none`; `None`: `--job-limit` applies.
    limit: Option<Option<u64>>,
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

struct Parsed {
    options: Options,
    specs: Vec<Spec>,
    write_only: bool,
    repo_batch: bool,
    /// `--job-limit`, for every job.
    job_limit: Option<u64>,
}

fn parse_args(mut args: sloplibc::args::Args) -> Result<Parsed, String> {
    let _ = args.next();
    let mut options =
        Options {
            concurrency: 1,
            limits: Limits::DEFAULT,
            hosts: None,
            resolv: None,
            dns_port: 0,
            stop_after_failure: false,
            anchors: None,
        };
    let mut job_limit = None;
    let mut specs: Vec<Spec> = Vec::new();
    let mut write_only = false;
    let mut repo_batch = false;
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
            b"--repo-batch" => repo_batch = true,
            b"--stop-after-failure" => options.stop_after_failure = true,
            b"--job-limit" => job_limit = Some(number(args.next()).ok_or_else(bad)?),
            b"--copies" => {
                let n = number(args.next()).ok_or_else(bad)? as usize;
                specs.last_mut().ok_or_else(bad)?.copies = n;
            }
            b"--limit" => {
                let value = args.next();
                let limit = if value == Some(b"none".as_slice()) { None } else { Some(number(value).ok_or_else(bad)?) };
                specs.last_mut().ok_or_else(bad)?.limit = Some(limit);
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
                specs.push(Spec { path, content, resume, urls, copies: 1, dup_of: None, limit: None });
            }
            _ => return Err(bad()),
        }
    }
    Ok(Parsed { options, specs, write_only, repo_batch, job_limit })
}

/// Prints one event; `started` is the run's start on the monotonic clock.
fn report(event: Event<'_>, started: u64) {
    let _ = match event {
        Event::Attempt { job, mirror, url } => outln!("event attempt {} {} {}", job, mirror, url),
        Event::Redirect { job, url } => outln!("event redirect {} {}", job, url),
        Event::Progress { job, done, total } => match total {
            Some(total) => outln!("event progress {} {} {}", job, done, total),
            None => outln!("event progress {} {} -", job, done),
        },
        Event::MirrorFailed { job, mirror, url: _, error } => outln!("event failed {} {} {}", job, mirror, describe(error))
            .and_then(|_| outln!("event message {} {} {}", job, mirror, error)),
        Event::Finished { job } => {
            let at = spam::net::now_ms().unwrap_or(0).saturating_sub(started);
            outln!("event finished {} {}", job, at)
        }
    };
}

/// `--repo-batch`: the jobs through `repo_http::download_all`.
fn repo_batch(options: &Options, specs: &[Spec], observer: &mut dyn FnMut(Event<'_>)) {
    spam::repo_http::set_limits(options.limits);
    let requests: Vec<Request> =
        specs.iter().map(|s| Request { urls: s.urls.clone(), content: s.content }).collect();
    match spam::repo_http::download_all(&requests, options.concurrency, options.anchors.clone(), observer) {
        Ok(results) => {
            for (i, result) in results.iter().enumerate() {
                let _ = match result {
                    Ok(got) => outln!("result {} ok {} {}", i, got.bytes.len(), got.server),
                    Err((_, why)) => outln!("result {} fail {}", i, why),
                };
            }
        }
        Err(error) => {
            let _ = outln!("run error {:?}", error);
        }
    }
}

fn main_http(args: sloplibc::args::Args) -> i32 {
    let Parsed { options, specs, write_only, repo_batch: batch, job_limit } = match parse_args(args) {
        Ok(parsed) => parsed,
        Err(message) => {
            let _ = errln!("spam-http-test: {}", message);
            return 2;
        }
    };
    let before = count_fds();
    let started = spam::net::now_ms().unwrap_or(0);
    let mut jobs = Vec::new();
    let mut sinks = Vec::new();
    let mut peak = 0;
    let mut observer = |event: Event<'_>| {
        // Sample the open descriptors while transfers hold their sockets.
        if matches!(event, Event::Progress { .. } | Event::Attempt { .. }) {
            peak = peak.max(count_fds().unwrap_or(0));
        }
        report(event, started);
    };
    if batch {
        repo_batch(&options, &specs, &mut observer);
        let _ = outln!("fds {} {} {}", before.unwrap_or(usize::MAX), count_fds().unwrap_or(0), peak);
        return 0;
    }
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
            let urls = spec.urls.clone();
            let limit_ms = spec.limit.unwrap_or(job_limit);
            jobs.push(Job { urls, redirect_origins: None, sink: fd, content: spec.content, resume: spec.resume, limit_ms });
        }
    }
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
