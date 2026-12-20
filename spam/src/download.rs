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
//! the job at once. A cut transfer of a file with a known SHA-256 continues on the
//! next mirror with `Range`; one without a known SHA-256 starts there from zero, and
//! a mirror whose continued attempt ends in a mismatch is retried once from zero
//! (D-118). Progress is reported through [`Event`]s; drawing it is the
//! caller's job.
//!
//! Name resolution (`slop_resolve`) blocks the loop while it runs, bounded by the
//! connect limit, the looking job's own deadline and the next future deadline
//! across running jobs (D-118, 192.b). Each mirror refreshes this cap;
//! expired jobs are handled when the loop resumes. Numeric addresses and
//! /etc/hosts names do not wait. Hashing a finished file also blocks the loop; the other jobs'
//! deadlines are then enforced only afterwards (owners' answer 191.a: hashing
//! is not counted, D-118).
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

use crate::http::{Error, Fetch, Limits, Refused, Transfer};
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
    /// `max_size` bytes, and the caller verifies the content itself. Since nothing
    /// could detect a splice, such a file is never continued on another mirror:
    /// each mirror is asked for the whole file (D-118).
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
    /// All configured origins for this repository, even for single-server
    /// probes. None for callers outside the repository transport.
    pub redirect_origins: Option<Rc<[Url]>>,
    /// An open, writable regular file that receives the bytes (readable too for
    /// [`Content::Known`]). The caller owns it. No two jobs may use the same file.
    pub sink: i32,
    /// The expected file; its size (1 to `i64::MAX`) bounds the sink.
    pub content: Content,
    /// Keep the sink's present content and request only the rest with `Range`;
    /// otherwise the sink is truncated first. A sink longer than the size bound is
    /// truncated either way.
    pub resume: bool,
    /// One deadline for this job across all its mirrors, attempts and redirects,
    /// in milliseconds from its first attempt (owners' answer, D-118); the
    /// per-attempt limits still apply. `None`: no such deadline. Each job has its
    /// own, so the caller can size it to the job's mirrors (PR #129 review).
    pub limit_ms: Option<u64>,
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
    /// After the first failed job start no further job (D-118, review of PR #129):
    /// the running ones finish, the queued ones fail with no attempt.
    pub stop_after_failure: bool,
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
    /// An attempt failed; another mirror may follow. `url` is the URL on which it
    /// failed (after redirects, the redirect target).
    MirrorFailed { job: usize, mirror: usize, url: &'a Url, error: &'a Error },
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
    /// This attempt is the one retry from zero of a mirror whose resumed attempt
    /// ended in a mismatch.
    retried: bool,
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

/// Truncates a sink to nothing and positions it at the start.
fn empty_sink(sink: i32) -> Result<(), Error> {
    // SAFETY: plain integer arguments.
    if unsafe { c::ftruncate(sink, 0) } != 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    // SAFETY: plain integer arguments.
    if unsafe { c::lseek(sink, 0, c::SEEK_SET) } < 0 {
        return Err(Error::Sink(ffi::errno()));
    }
    Ok(())
}

struct Runner<'a, 'o> {
    jobs: &'a [Job],
    limits: Limits,
    anchors: Option<Rc<TrustAnchors>>,
    resolver: Resolver,
    results: Vec<Option<Outcome>>,
    observer: &'o mut dyn FnMut(Event<'_>),
    /// A job has failed (acted on only with `Options::stop_after_failure`).
    failed: bool,
    /// Each job's deadline (`Job::limit_ms`) once it has started.
    job_deadlines: Vec<Option<u64>>,
}

impl Runner<'_, '_> {
    /// Starts an attempt on `mirror` or later mirrors of `job`, from a sink holding
    /// `written` bytes, avoiding the servers in `refused`. Records the job's result
    /// if no attempt could start.
    /// `retried`: the first attempt is the retry from zero of `mirror` (D-118).
    /// `owner`: the mirror whose bytes the sink holds (the first one for bytes the
    /// caller kept from an earlier run).
    #[allow(clippy::too_many_arguments)]
    fn start(
        &mut self,
        job: usize,
        mut mirror: usize,
        mut written: u64,
        mut attempts: Vec<(usize, Error)>,
        refused: Vec<Refused>,
        mut retried: bool,
        owner: usize,
    ) -> Option<Active> {
        let spec = &self.jobs[job];
        if self.job_deadlines[job].is_none() {
            if let (Some(limit), Ok(now)) = (spec.limit_ms, net::now_ms()) {
                self.job_deadlines[job] = Some(now.saturating_add(limit));
            }
        }
        while let Some(url) = spec.urls.get(mirror) {
            if self.job_deadlines[job].is_some_and(|d| net::now_ms().is_ok_and(|now| now >= d)) {
                attempts.push((mirror, Error::JobTimeout));
                break;
            }
            // A file nobody can check is never continued on another server: that
            // server is asked for the whole file (D-118). The bytes stay in the sink
            // until another server is really asked, so a job that ends here keeps
            // them as before.
            if written > 0 && mirror != owner && spec.content.sha256().is_none() {
                if let Err(e) = empty_sink(spec.sink) {
                    attempts.push((mirror, e));
                    break;
                }
                written = 0;
                (self.observer)(Event::Progress { job, done: 0, total: None });
            }
            (self.observer)(Event::Attempt { job, mirror, url });
            let started = net::now_ms().map_err(Error::Local).and_then(|now| {
                self.cap_lookups(now);
                let fetch = Fetch {
                    redirect_origins: spec.redirect_origins.clone(),
                    url: url.clone(),
                    sink: spec.sink,
                    written,
                    max_size: spec.content.max_size(),
                    expect: spec.content.sha256(),
                    anchors: self.anchors.clone(),
                    refused: refused.clone(),
                    deadline: self.job_deadlines[job],
                };
                Transfer::start(fetch, self.limits, &mut self.resolver, now)
            });
            match started {
                Ok(transfer) => return Some(Active { job, mirror, transfer, attempts, refused, revents: 0, retried }),
                Err(error) => {
                    (self.observer)(Event::MirrorFailed { job, mirror, url, error: &error });
                    let last = error.is_final();
                    attempts.push((mirror, error));
                    if last {
                        break;
                    }
                    mirror += 1;
                    retried = false;
                }
            }
        }
        self.finish(job, Err(Failure { attempts }));
        None
    }

    /// Cuts each lookup short at the next future overall limit of the running jobs
    /// (started, not finished), the starting one included (owners' answer 192.b,
    /// D-118). Recompute for each mirror because the previous one may have blocked.
    /// Deadlines at or before now are left out: that job has reached its limit and
    /// ends at the next loop step, and a cap in the past would fail the lookup at
    /// once (issue #191).
    fn cap_lookups(&mut self, now: u64) {
        let earliest = self
            .job_deadlines
            .iter()
            .zip(&self.results)
            .filter(|(_, result)| result.is_none())
            .filter_map(|(deadline, _)| *deadline)
            .filter(|deadline| *deadline > now)
            .min();
        self.resolver.cap_at(earliest);
    }

    fn finish(&mut self, job: usize, outcome: Outcome) {
        self.failed |= outcome.is_err();
        self.results[job] = Some(outcome);
        (self.observer)(Event::Finished { job });
    }

    /// Handles a failed attempt: the next mirror, or the end of the job.
    ///
    /// Two rules keep one server's bytes from spoiling another's (D-118, review of
    /// PR #129): a file without a known SHA-256 (`Content::Bounded`) is never
    /// continued on another server, the next one is asked for the whole file (see
    /// [`Runner::start`]); and when an attempt whose sink held bytes it did not
    /// fetch itself ends in a mismatch, that says nothing about this server, so it
    /// is asked once more for the whole file before the next one. A retry starts
    /// from zero, so it is never retried again: a job makes at most `2 x mirrors`
    /// attempts.
    fn failed(&mut self, mut active: Active, error: Error) -> Option<Active> {
        (self.observer)(Event::MirrorFailed {
            job: active.job,
            mirror: active.mirror,
            url: active.transfer.url(),
            error: &error,
        });
        let job = active.job;
        let retry = error == Error::Mismatch && active.transfer.continued() && !active.retried;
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
            (self.observer)(Event::Progress { job, done, total: None });
        }
        let last = error.is_final();
        active.attempts.push((active.mirror, error));
        match kept {
            Err(sink_error) => {
                active.attempts.push((active.mirror, sink_error));
                self.finish(job, Err(Failure { attempts: active.attempts }));
                None
            }
            Ok(_) if last => {
                self.finish(job, Err(Failure { attempts: active.attempts }));
                None
            }
            Ok(written) => {
                drop(active.transfer);
                if retry {
                    self.start(job, active.mirror, written, active.attempts, active.refused, true, active.mirror)
                } else {
                    self.start(job, active.mirror + 1, written, active.attempts, active.refused, false, active.mirror)
                }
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
        failed: false,
        job_deadlines: vec![None; jobs.len()],
    };
    let mut buffer = vec![0u8; RECV_BUFFER];
    let mut active: Vec<Active> = Vec::new();
    let mut next_job = 0;
    loop {
        while !(options.stop_after_failure && runner.failed)
            && active.len() < options.concurrency
            && next_job < jobs.len()
        {
            let job = next_job;
            next_job += 1;
            match prepare_sink(&jobs[job]) {
                Ok(written) => {
                    if let Some(a) = runner.start(job, 0, written, Vec::new(), Vec::new(), false, 0) {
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
            // Past the job's deadline a ready socket is read once more, and the
            // job ends unless that read finished the file (D-118, PR #129
            // reviews): bytes that were waiting while another job's step blocked
            // the loop are still taken, and a socket that is always readable
            // cannot keep the job alive. Ready descriptors come before an
            // attempt's own limits, so data that arrived in time is not lost to a
            // limit that passed while the loop was busy. A TLS response that is
            // already complete by its length and only waits for close_notify is
            // finished then as at the end of that wait (`on_timer`; the
            // transfer's deadline includes the job's), not failed (D-120).
            let expired = runner.job_deadlines[a.job].is_some_and(|d| now >= d);
            let step = if a.revents != 0 {
                let revents = a.revents;
                a.revents = 0;
                runner.cap_lookups(now);
                let step = a.transfer.on_ready(revents, now, &mut buffer, &mut runner.resolver);
                match step {
                    // A synchronous fallback lookup can hold the loop past
                    // both limits. Prefer the whole-job timeout in that case.
                    Err(Error::ConnectTimeout | Error::HandshakeTimeout | Error::TotalTimeout)
                        if expired => Err(Error::JobTimeout),
                    Ok(progress) if expired && !progress.complete => Err(Error::JobTimeout),
                    other => other,
                }
            } else if expired && !a.transfer.awaiting_close() {
                Err(Error::JobTimeout)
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
