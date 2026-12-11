//! Downloads with mirrors and resume, several at a time in one process (Stage 8 #10,
//! D-092).
//!
//! [`run`] fetches every [`Job`] into its sink file. At most
//! [`Options::concurrency`] transfers run at once, all on non-blocking sockets
//! waited for with one `poll` (owner decision: one process, like pacman; no threads
//! or worker processes). Each job has an ordered list of mirror URLs; when an attempt
//! fails for a reason that is the mirror's (network, HTTP status, malformed
//! response, time limit, size bound), the next mirror is tried in order (owner
//! decision). A local failure (the sink, `socket`, `poll`, invalid arguments) ends
//! the job at once. Progress is reported through [`Event`]s; drawing it is the
//! caller's job.
//!
//! Name resolution (`slop_resolve`) blocks the loop while it runs, bounded by the
//! connect limit; numeric addresses and /etc/hosts names do not wait.
//!
//! `https://` URLs (Stage 8 #13 part 5, D-119) need [`Options::anchors`]: without
//! them a job with an `https://` mirror is refused before anything is downloaded, and
//! a redirect to `https://` fails that mirror. Every TLS connection is verified for
//! the host of the URL it fetches; a refused server certificate fails that mirror and
//! the next one is tried (owners' answer of 2026-12-07 to D-119 question 1). That
//! server (its TLS name and port) is not contacted again for the same job, by a later
//! mirror or by a redirect (the maintainer's P2 of 2026-12-07); the next job tries it
//! again (owners' answer 144.a of 2026-12-11).

use alloc::ffi::CString;
use alloc::rc::Rc;
use alloc::vec;
use alloc::vec::Vec;

use sloplibc::ffi;
use sloplibc::net::{self as c, Pollfd};

use sloptls::TrustAnchors;

use crate::http::{Error, Limits, Refused, Transfer};
use crate::net::{self, Resolver};
use crate::url::Url;

/// The largest accepted [`Options::concurrency`].
pub const MAX_CONCURRENCY: usize = 16;
/// The most mirrors one job may list.
pub const MAX_MIRRORS: usize = 16;
/// The most jobs in one call.
pub const MAX_JOBS: usize = 4096;
/// The `recv` buffer shared by all transfers (over TLS, half of it receives and half
/// takes the decrypted data).
const RECV_BUFFER: usize = 32 * 1024;
/// The longest single `poll` wait; deadlines are rechecked after it.
const MAX_POLL_MS: u64 = 60_000;

/// What a job's file must be.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Content {
    /// Exactly `size` bytes with this SHA-256, as signed metadata states them (every
    /// package and every file a snapshot lists). The library verifies the whole
    /// file before it reports success; a mismatch fails that mirror, empties the
    /// sink and starts the next mirror from zero (D-092, owner answer 1). The sink
    /// must be open for reading and writing.
    Known { size: u64, sha256: [u8; 32] },
    /// A file whose size and digest nobody can know beforehand (for example
    /// repository timestamp metadata, which a size bound protects): at most
    /// `max_size` bytes, and the caller verifies the content itself.
    Bounded { max_size: u64 },
}

impl Content {
    /// The size the sink may never exceed.
    pub fn max_size(&self) -> u64 {
        match *self {
            Content::Known { size, .. } => size,
            Content::Bounded { max_size } => max_size,
        }
    }

    fn sha256(&self) -> Option<[u8; 32]> {
        match *self {
            Content::Known { sha256, .. } => Some(sha256),
            Content::Bounded { .. } => None,
        }
    }
}

/// One file to download.
pub struct Job {
    /// The file's URL on each mirror, in the order to try them (1 to
    /// [`MAX_MIRRORS`]). [`Url::child`] builds them from mirror base URLs.
    pub urls: Vec<Url>,
    /// An open, writable regular file that receives the bytes (readable too for
    /// [`Content::Known`]). The caller owns it. No two jobs may use the same file.
    pub sink: i32,
    /// The expected file; its size (1 to `i64::MAX`) bounds the sink.
    pub content: Content,
    /// Keep the sink's present content and request only the rest with `Range`;
    /// otherwise the sink is truncated first. A sink longer than the size bound is
    /// truncated either way.
    pub resume: bool,
}

/// Settings for one [`run`].
pub struct Options {
    /// Transfers at the same time, 1 to [`MAX_CONCURRENCY`]. The product default
    /// is chosen by the caller.
    pub concurrency: usize,
    pub limits: Limits,
    /// Resolver files instead of /etc/hosts and /etc/resolv.conf, and the
    /// nameservers' port (0 for 53); for tests.
    pub hosts: Option<CString>,
    pub resolv: Option<CString>,
    pub dns_port: u16,
    /// The CA certificates that `https://` servers are verified against (from the
    /// file the user names; no CA certificates are shipped, D-094). Shared by every
    /// connection. `None`: `https://` is refused.
    pub anchors: Option<Rc<TrustAnchors>>,
}

/// What [`run`] reports while it works. `job` is an index into the jobs.
#[derive(Debug)]
pub enum Event<'a> {
    /// An attempt on mirror `mirror` begins.
    Attempt { job: usize, mirror: usize, url: &'a Url },
    /// A redirect is being followed.
    Redirect { job: usize, url: &'a Url },
    /// The sink now holds `done` bytes; `total` once the response tells it. Also
    /// sent after a failed attempt, with the length the sink was cut back to.
    Progress { job: usize, done: u64, total: Option<u64> },
    /// An attempt failed; another mirror may follow.
    MirrorFailed { job: usize, mirror: usize, error: &'a Error },
    /// The job is finished: see its result.
    Finished { job: usize },
}

/// A finished download.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Success {
    /// The sink's length.
    pub size: u64,
    /// The mirror that completed it.
    pub mirror: usize,
    /// Its final URL, after redirects.
    pub url: Url,
}

/// A failed download: each attempt's mirror and error, in order. The sink holds
/// at most the size bound: see [`crate::http::Transfer::fail`] for what is kept.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Failure {
    pub attempts: Vec<(usize, Error)>,
}

impl Failure {
    /// The last attempt's error.
    pub fn error(&self) -> Option<&Error> {
        self.attempts.last().map(|(_, e)| e)
    }
}

pub type Outcome = Result<Success, Failure>;

struct Active {
    job: usize,
    mirror: usize,
    transfer: Transfer,
    attempts: Vec<(usize, Error)>,
    /// The `https://` servers whose certificate was refused for this job (at most one
    /// per attempt, so at most [`MAX_MIRRORS`]); never contacted again for it.
    refused: Vec<Refused>,
    revents: i16,
}

/// Checks every argument before any sink is touched. Each sink must be a regular
/// file (a pipe, device or socket is refused: it cannot be truncated, resumed or
/// verified), and no two jobs may write the same file: the same descriptor, or
/// distinct descriptors on the same device and inode (opened twice, a hard link, a
/// `dup`) would let one job truncate or overwrite another's output.
fn validate(jobs: &[Job], options: &Options) -> Result<(), Error> {
    options.limits.validate()?;
    if !(1..=MAX_CONCURRENCY).contains(&options.concurrency) {
        return Err(Error::Invalid("concurrency out of range"));
    }
    if jobs.len() > MAX_JOBS {
        return Err(Error::Invalid("too many downloads"));
    }
    let mut files: Vec<(u64, u64)> = Vec::with_capacity(jobs.len());
    for (i, job) in jobs.iter().enumerate() {
        if job.urls.is_empty() || job.urls.len() > MAX_MIRRORS {
            return Err(Error::Invalid("mirror count out of range"));
        }
        let size = job.content.max_size();
        if size == 0 || i64::try_from(size).is_err() {
            return Err(Error::Invalid("maximum size out of range"));
        }
        // D-119 open questions, conservative answers: never https:// without trust
        // anchors, and no mirror list that mixes http:// and https://.
        let https = job.urls.iter().filter(|url| url.is_https()).count();
        if https > 0 && options.anchors.is_none() {
            return Err(Error::NoTrustAnchors);
        }
        if https > 0 && https < job.urls.len() {
            return Err(Error::Invalid("mirrors mix http:// and https://"));
        }
        if jobs[..i].iter().any(|other| other.sink == job.sink) {
            return Err(Error::Invalid("two downloads share a sink"));
        }
        let mut st = core::mem::MaybeUninit::zeroed();
        // SAFETY: `st` is writable memory of the size and alignment of struct stat.
        if unsafe { ffi::fstat(job.sink, st.as_mut_ptr()) } != 0 {
            return Err(Error::Sink(ffi::errno()));
        }
        // SAFETY: fstat succeeded and initialised the structure.
        let st: ffi::Stat = unsafe { st.assume_init() };
        if st.st_mode & ffi::S_IFMT != ffi::S_IFREG {
            return Err(Error::Invalid("sink is not a regular file"));
        }
        if files.contains(&(st.st_dev, st.st_ino)) {
            return Err(Error::Invalid("two downloads write the same file"));
        }
        files.push((st.st_dev, st.st_ino));
        if job.content.sha256().is_some() {
            // SAFETY: F_GETFL takes no further argument.
            let flags = unsafe { ffi::fcntl(job.sink, ffi::F_GETFL) };
            if flags < 0 {
                return Err(Error::Sink(ffi::errno()));
            }
            if flags & ffi::O_ACCMODE != ffi::O_RDWR {
                return Err(Error::Invalid("sink must be open for reading and writing"));
            }
        }
    }
    Ok(())
}

/// The sink length to start from: its size if resuming and within the bound,
/// else 0 after truncating. The sink is positioned at that length.
fn prepare_sink(job: &Job) -> Result<u64, Error> {
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: as in `validate`.
    if unsafe { ffi::fstat(job.sink, st.as_mut_ptr()) } != 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    // SAFETY: fstat succeeded.
    let st: ffi::Stat = unsafe { st.assume_init() };
    let size = u64::try_from(st.st_size).unwrap_or(u64::MAX);
    let keep = if job.resume && size <= job.content.max_size() { size } else { 0 };
    let keep_off = i64::try_from(keep).map_err(|_| Error::Sink(c::EINVAL))?;
    if keep != size {
        // SAFETY: plain integer arguments.
        if unsafe { c::ftruncate(job.sink, keep_off) } != 0 {
            return Err(Error::Sink(ffi::errno()));
        }
    }
    // SAFETY: plain integer arguments.
    if unsafe { c::lseek(job.sink, keep_off, c::SEEK_SET) } < 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    Ok(keep)
}

struct Runner<'a, 'o> {
    jobs: &'a [Job],
    limits: Limits,
    anchors: Option<Rc<TrustAnchors>>,
    resolver: Resolver,
    results: Vec<Option<Outcome>>,
    observer: &'o mut dyn FnMut(Event<'_>),
}

impl Runner<'_, '_> {
    /// Starts an attempt on `mirror` or later mirrors of `job`, from a sink holding
    /// `written` bytes, avoiding the servers in `refused`. Records the job's result
    /// if no attempt could start.
    fn start(
        &mut self,
        job: usize,
        mut mirror: usize,
        written: u64,
        mut attempts: Vec<(usize, Error)>,
        refused: Vec<Refused>,
    ) -> Option<Active> {
        let spec = &self.jobs[job];
        while let Some(url) = spec.urls.get(mirror) {
            (self.observer)(Event::Attempt { job, mirror, url });
            let started = net::now_ms().map_err(Error::Local).and_then(|now| {
                Transfer::start(
                    url.clone(),
                    spec.sink,
                    written,
                    spec.content.max_size(),
                    spec.content.sha256(),
                    self.limits,
                    self.anchors.clone(),
                    &refused,
                    &mut self.resolver,
                    now,
                )
            });
            match started {
                Ok(transfer) => return Some(Active { job, mirror, transfer, attempts, refused, revents: 0 }),
                Err(error) => {
                    (self.observer)(Event::MirrorFailed { job, mirror, error: &error });
                    let last = error.is_final();
                    attempts.push((mirror, error));
                    if last {
                        break;
                    }
                    mirror += 1;
                }
            }
        }
        self.finish(job, Err(Failure { attempts }));
        None
    }

    fn finish(&mut self, job: usize, outcome: Outcome) {
        self.results[job] = Some(outcome);
        (self.observer)(Event::Finished { job });
    }

    /// Handles a failed attempt: the next mirror, or the end of the job.
    fn failed(&mut self, mut active: Active, error: Error) -> Option<Active> {
        (self.observer)(Event::MirrorFailed { job: active.job, mirror: active.mirror, error: &error });
        // D-119 (the maintainer's P2 of 2026-12-07): a refused certificate is never
        // tried again on that server for this file, whichever mirror or redirect
        // leads there. One entry per attempt at most; the bound is a safeguard.
        if let Some(refusal) = active.transfer.refusal(&error) {
            if active.refused.len() < MAX_MIRRORS && !active.refused.iter().any(|r| r.name == refusal.name && r.port == refusal.port) {
                active.refused.push(refusal);
            }
        }
        let kept = active.transfer.fail(&error);
        if let Ok(done) = kept {
            (self.observer)(Event::Progress { job: active.job, done, total: None });
        }
        let last = error.is_final();
        active.attempts.push((active.mirror, error));
        match kept {
            Err(sink_error) => {
                active.attempts.push((active.mirror, sink_error));
                self.finish(active.job, Err(Failure { attempts: active.attempts }));
                None
            }
            Ok(_) if last => {
                self.finish(active.job, Err(Failure { attempts: active.attempts }));
                None
            }
            Ok(written) => {
                let job = active.job;
                drop(active.transfer);
                self.start(job, active.mirror + 1, written, active.attempts, active.refused)
            }
        }
    }

    /// Reports what one step did and finishes the job if it is complete.
    fn progressed(&mut self, active: Active, progress: crate::http::Progress) -> Option<Active> {
        let job = active.job;
        if progress.redirected {
            (self.observer)(Event::Redirect { job, url: active.transfer.url() });
        }
        if progress.wrote || progress.complete {
            (self.observer)(Event::Progress {
                job,
                done: active.transfer.written(),
                total: active.transfer.total(),
            });
        }
        if progress.complete {
            let success = Success {
                size: active.transfer.written(),
                mirror: active.mirror,
                url: active.transfer.url().clone(),
            };
            self.finish(job, Ok(success));
            return None;
        }
        Some(active)
    }
}

/// Downloads every job; returns one outcome per job, in order. An `Err` means the
/// arguments were invalid (nothing was downloaded) or `poll` or the clock failed;
/// then the sinks of the transfers that were running keep whatever they held at
/// that moment (at most their size bound, never reported as complete).
pub fn run(jobs: &[Job], options: &Options, observer: &mut dyn FnMut(Event<'_>)) -> Result<Vec<Outcome>, Error> {
    validate(jobs, options)?;
    let mut runner = Runner {
        jobs,
        limits: options.limits,
        anchors: options.anchors.clone(),
        resolver: Resolver::new(options.hosts.clone(), options.resolv.clone(), options.dns_port),
        results: (0..jobs.len()).map(|_| None).collect(),
        observer,
    };
    let mut buffer = vec![0u8; RECV_BUFFER];
    let mut active: Vec<Active> = Vec::new();
    let mut next_job = 0;
    loop {
        while active.len() < options.concurrency && next_job < jobs.len() {
            let job = next_job;
            next_job += 1;
            match prepare_sink(&jobs[job]) {
                Ok(written) => {
                    if let Some(a) = runner.start(job, 0, written, Vec::new(), Vec::new()) {
                        active.push(a);
                    }
                }
                Err(error) => runner.finish(job, Err(Failure { attempts: vec![(0, error)] })),
            }
        }
        if active.is_empty() {
            break;
        }
        let now = net::now_ms().map_err(Error::Local)?;
        let mut fds: Vec<Pollfd> = Vec::with_capacity(active.len());
        let mut wait = MAX_POLL_MS;
        for a in &active {
            wait = wait.min(a.transfer.deadline().saturating_sub(now));
            let (fd, events) = a.transfer.interest().unwrap_or((-1, 0));
            fds.push(Pollfd { fd, events, revents: 0 });
        }
        // SAFETY: `fds` holds `fds.len()` initialised pollfd structures.
        let n = unsafe { c::poll(fds.as_mut_ptr(), fds.len() as u64, wait as i32) };
        if n < 0 {
            let errno = ffi::errno();
            if errno == ffi::EINTR {
                continue;
            }
            return Err(Error::Local(errno));
        }
        for (a, pfd) in active.iter_mut().zip(&fds) {
            a.revents = pfd.revents;
        }
        let mut still = Vec::with_capacity(active.len());
        for mut a in active {
            // A step of an earlier transfer may have blocked (a lookup, hashing a
            // finished file), so the clock is read for each one.
            let now = net::now_ms().map_err(Error::Local)?;
            // Ready descriptors first, so data that arrived in time is not lost to a
            // deadline that passed while the loop was busy.
            let step = if a.revents != 0 {
                let revents = a.revents;
                a.revents = 0;
                a.transfer.on_ready(revents, now, &mut buffer, &mut runner.resolver)
            } else if now >= a.transfer.deadline() {
                a.transfer.on_timer(now)
            } else {
                still.push(a);
                continue;
            };
            let next = match step {
                Ok(progress) => runner.progressed(a, progress),
                Err(error) => runner.failed(a, error),
            };
            if let Some(a) = next {
                still.push(a);
            }
        }
        active = still;
    }
    Ok(runner.results.into_iter().map(|r| r.unwrap_or_else(|| Err(Failure { attempts: Vec::new() }))).collect())
}
