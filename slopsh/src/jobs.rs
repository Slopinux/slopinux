//! Jobs and job control (D-030).
//!
//! Every asynchronous list (`&`) becomes a job. Job control ("monitor mode") is on
//! in an interactive shell that is the terminal's foreground process group: then
//! each foreground or background job gets its own process group, the foreground one
//! owns the terminal, and Ctrl-Z/Ctrl-C reach only that job. Without job control
//! (scripts, subshells) commands stay in the shell's process group, and background
//! jobs ignore SIGINT/SIGQUIT and read /dev/null.
//!
//! A job records its processes, each one running, stopped or done with its wait
//! status. The shell only ever waits for pids it started, so it never reaps a
//! pipeline stage or command substitution that another part of the shell is
//! waiting for.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_DUPFD_CLOEXEC, O_CLOEXEC, O_RDONLY};
use sloplibc::poll::{self, PollFd, POLLIN};
use sloplibc::process::{self, Pid, WaitStatus, WCONTINUED, WNOHANG, WUNTRACED};
use sloplibc::rt::_exit;
use sloplibc::signal::{self, SigSet, SIGCONT, SIGINT, SIGTSTP, SIG_BLOCK, SIG_SETMASK};
use sloplibc::termios::{self, Termios, TCSADRAIN};

use crate::diag::{emit, flush_stdout};
use crate::process::{close_fd, dup_fd, wait};
use crate::shell::{span, Shell, FD_MAX, OPT_MONITOR, OPT_PIPEFAIL};
use crate::{err_raw, out, say, signals};

const JOBS_MAX: usize = 1024;

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Running,
    Stopped,
    Done,
}

#[derive(Clone, Copy)]
struct Process {
    pid: Pid,
    state: State,
    /// The wait status when stopped or done.
    status: WaitStatus,
}

pub struct Job {
    id: u32,
    /// 0 without job control.
    pgid: Pid,
    processes: Vec<Process>,
    text: Vec<u8>,
    /// Larger: more recently started, stopped or continued in the background.
    sequence: u64,
    /// The last state a notification wrote.
    reported: State,
    /// Named by an operand of `jobs`.
    selected: bool,
    /// Terminal modes saved when it stopped.
    modes: Option<Termios>,
}

pub struct Jobs {
    list: Vec<Job>,
    sequence: u64,
    monitor: bool,
    tty_fd: Fd,
    shell_pgid: Pid,
    original_pgid: Pid,
    shell_modes: Option<Termios>,
    /// Status changes collected by `poll_jobs`.
    changes: u64,
}

impl Jobs {
    pub fn new() -> Jobs {
        Jobs {
            list: Vec::new(),
            sequence: 0,
            monitor: false,
            tty_fd: -1,
            shell_pgid: 0,
            original_pgid: 0,
            shell_modes: None,
            changes: 0,
        }
    }
}

impl Default for Jobs {
    fn default() -> Self {
        Jobs::new()
    }
}

/// How a process is started.
pub struct Launch {
    /// The process group to join; 0: lead a new one.
    pub pgid: Pid,
    /// Give it the terminal (job control only).
    pub foreground: bool,
    /// An asynchronous list.
    pub background: bool,
    /// Part of a job (not a command substitution).
    pub job: bool,
}

/// Job control needs the terminal and the foreground process group.
fn enable_monitor(shell: &mut Shell) -> Result<(), ()> {
    let fd = match fd::fcntl(0, F_DUPFD_CLOEXEC, FD_MAX + 1) {
        Ok(fd) => fd,
        Err(error) => {
            say!(b"no job control: ", error);
            return Err(());
        }
    };
    let pgid = process::getpgrp();
    if termios::tcgetpgrp(fd) != Ok(pgid) {
        say!(b"no job control: not the terminal's foreground process group");
        let _ = close_fd(fd);
        return Err(());
    }
    let jobs = &mut shell.jobs;
    jobs.original_pgid = pgid;
    if pgid != shell.pid {
        // Lead a process group of our own.
        if let Err(error) = process::setpgid(0, 0).and_then(|()| termios::tcsetpgrp(fd, shell.pid)) {
            say!(b"no job control: ", error);
            let _ = close_fd(fd);
            return Err(());
        }
    }
    jobs.shell_pgid = shell.pid;
    jobs.tty_fd = fd;
    jobs.monitor = true;
    shell.options |= OPT_MONITOR;
    jobs.shell_modes = termios::tcgetattr(fd).ok();
    Ok(())
}

pub fn init(shell: &mut Shell) {
    if shell.interactive {
        let _ = enable_monitor(shell);
    }
}

/// `set -m`/`set +m`. Turning job control off keeps the shell in its own process
/// group and the terminal descriptor (to hand the terminal back on exit); commands
/// then run in the shell's group and do not get the terminal of their own.
pub fn monitor(shell: &mut Shell, on: bool) -> Result<(), ()> {
    if on == shell.jobs.monitor {
        return Ok(());
    }
    if on && shell.jobs.tty_fd < 0 {
        return enable_monitor(shell);
    }
    shell.jobs.monitor = on;
    if on {
        shell.options |= OPT_MONITOR;
    } else {
        shell.options &= !OPT_MONITOR;
    }
    Ok(())
}

pub fn finish(shell: &Shell) {
    let jobs = &shell.jobs;
    if jobs.tty_fd >= 0 && jobs.original_pgid != jobs.shell_pgid {
        let _ = termios::tcsetpgrp(jobs.tty_fd, jobs.original_pgid);
    }
}

/// Forks; 0 in the child.
pub fn fork(shell: &mut Shell, launch: &mut Launch) -> Result<Pid, ()> {
    let grouped = shell.jobs.monitor && launch.job;
    // Nothing may arrive in the child before it has set its dispositions and mask
    // (a background job must already ignore SIGINT when it first runs).
    let saved = match signal::sigprocmask(SIG_BLOCK, Some(&SigSet::full())) {
        Ok(saved) => saved,
        Err(error) => {
            say!(b"sigprocmask: ", error);
            return Err(());
        }
    };
    let result = process::fork();
    if result != Ok(0) {
        let _ = signal::sigprocmask(SIG_SETMASK, Some(&saved));
    }
    let pid = match result {
        Ok(pid) => pid,
        Err(error) => {
            say!(b"fork: ", error);
            return Err(());
        }
    };
    if pid == 0 {
        let jobs = &mut shell.jobs;
        let was_monitor = jobs.monitor;
        if grouped {
            let pgid = if launch.pgid != 0 { launch.pgid } else { process::getpid() };
            let _ = process::setpgid(0, pgid);
            if launch.foreground {
                // Signals, SIGTTOU included, are blocked here.
                let _ = termios::tcsetpgrp(jobs.tty_fd, pgid);
            }
        }
        if jobs.tty_fd >= 0 {
            let _ = close_fd(jobs.tty_fd);
        }
        jobs.tty_fd = -1;
        jobs.monitor = false;
        jobs.list.clear();
        shell.options &= !OPT_MONITOR;
        shell.interactive = false;
        let unmonitored_background = launch.background && !was_monitor;
        signals::child(shell, unmonitored_background);
        if unmonitored_background {
            // POSIX: an asynchronous list without job control reads /dev/null.
            let redirected = fd::open(b"/dev/null", O_RDONLY | O_CLOEXEC, 0)
                .and_then(|null| dup_fd(null, 0).map(|_| null));
            match redirected {
                Ok(null) => {
                    if null != 0 {
                        let _ = close_fd(null);
                    }
                }
                Err(error) => {
                    say!(b"/dev/null: ", error);
                    _exit(1);
                }
            }
        }
        return Ok(0);
    }
    if grouped {
        if launch.pgid == 0 {
            launch.pgid = pid;
        }
        // Also done by the child; whichever runs first wins (EACCES after exec).
        let _ = process::setpgid(pid, launch.pgid);
        if launch.foreground {
            let _ = termios::tcsetpgrp(shell.jobs.tty_fd, launch.pgid);
        }
    }
    Ok(pid)
}

fn exit_status(status: WaitStatus) -> i32 {
    if status.exited() {
        status.exit_status()
    } else if status.signaled() {
        128 + status.term_signal()
    } else if status.stopped() {
        128 + status.stop_signal()
    } else {
        1
    }
}

fn job_state(job: &Job) -> State {
    let mut stopped = false;
    for process in &job.processes {
        match process.state {
            State::Running => return State::Running,
            State::Stopped => stopped = true,
            State::Done => {}
        }
    }
    if stopped {
        State::Stopped
    } else {
        State::Done
    }
}

/// The status of a job is that of its last process; with `set -o pipefail`, of the
/// last process that failed.
fn job_status(shell_options: u32, job: &Job) -> i32 {
    if shell_options & OPT_PIPEFAIL != 0 {
        for process in job.processes.iter().rev() {
            let status = exit_status(process.status);
            if status != 0 {
                return status;
            }
        }
    }
    job.processes.last().map_or(0, |process| exit_status(process.status))
}

fn record(job: &mut Job, pid: Pid, status: WaitStatus) {
    for process in job.processes.iter_mut() {
        if process.pid != pid {
            continue;
        }
        if status.stopped() {
            process.state = State::Stopped;
        } else if status.continued() {
            process.state = State::Running;
            continue;
        } else {
            process.state = State::Done;
        }
        process.status = status;
    }
}

/// Collects every status change of the jobs' processes without blocking.
fn poll_jobs(jobs: &mut Jobs) {
    for job in jobs.list.iter_mut() {
        for i in 0..job.processes.len() {
            let process = job.processes[i];
            if process.state == State::Done {
                continue;
            }
            let result = loop {
                match process::waitpid(process.pid, WNOHANG | WUNTRACED | WCONTINUED) {
                    Err(Errno::EINTR) => continue,
                    other => break other,
                }
            };
            match result {
                Ok((pid, status)) if pid == process.pid => {
                    record(job, pid, status);
                    jobs.changes += 1;
                }
                Err(Errno::ECHILD) => {
                    // Not ours any more: nothing to report.
                    job.processes[i].state = State::Done;
                    job.processes[i].status = WaitStatus(0);
                }
                _ => {}
            }
        }
    }
}

/// The current job (`%+`) is the most recent; the previous (`%-`) the one before.
fn ranked(jobs: &Jobs, rank: usize) -> Option<usize> {
    let mut best: Option<usize> = None;
    let mut second: Option<usize> = None;
    for (index, job) in jobs.list.iter().enumerate() {
        if best.is_none_or(|best| job.sequence > jobs.list[best].sequence) {
            second = best;
            best = Some(index);
        } else if second.is_none_or(|second| job.sequence > jobs.list[second].sequence) {
            second = Some(index);
        }
    }
    if rank == 0 {
        best
    } else {
        second
    }
}

/// The pipeline text for listings: trailing blanks removed, one line.
fn copy_text(text: &[u8]) -> Vec<u8> {
    let mut end = text.len();
    while end > 0 && matches!(text[end - 1], b' ' | b'\t' | b'\n') {
        end -= 1;
    }
    text[..end].iter().map(|&c| if c == b'\n' { b' ' } else { c }).collect()
}

fn next_id(jobs: &Jobs) -> u32 {
    jobs.list.iter().map(|job| job.id).max().unwrap_or(0) + 1
}

/// Keeps the table bounded: forget the oldest finished jobs first.
fn make_room(jobs: &mut Jobs) -> Result<(), ()> {
    while jobs.list.len() >= JOBS_MAX {
        let oldest = jobs
            .list
            .iter()
            .enumerate()
            .filter(|(_, job)| job_state(job) == State::Done)
            .min_by_key(|(_, job)| job.sequence)
            .map(|(index, _)| index);
        let Some(oldest) = oldest else {
            return Err(());
        };
        jobs.list.remove(oldest);
    }
    Ok(())
}

fn new_job(pids: &[Pid], pgid: Pid, text: &[u8]) -> Job {
    Job {
        id: 0,
        pgid,
        processes: pids.iter().map(|&pid| Process { pid, state: State::Running, status: WaitStatus(0) }).collect(),
        text: copy_text(text),
        sequence: 0,
        reported: State::Running,
        selected: false,
        modes: None,
    }
}

/// Gives a job in the table its number and makes it the current one.
fn add_job(jobs: &mut Jobs, index: usize) {
    let id = next_id(jobs);
    jobs.sequence += 1;
    let sequence = jobs.sequence;
    let job = &mut jobs.list[index];
    job.id = id;
    job.sequence = sequence;
}

/// "Running", "Stopped (SIGTSTP)", "Done", "Done(3)" or "Terminated (SIGTERM)".
fn describe(job: &Job, out: &mut Vec<u8>) {
    match job_state(job) {
        State::Running => out.extend_from_slice(b"Running"),
        State::Stopped => {
            let signum = job
                .processes
                .iter()
                .find(|process| process.state == State::Stopped)
                .map_or(SIGTSTP, |process| process.status.stop_signal());
            out.extend_from_slice(b"Stopped (SIG");
            out.extend_from_slice(signals::name(signum).as_bytes());
            out.push(b')');
        }
        State::Done => {
            let status = job.processes.last().map_or(WaitStatus(0), |process| process.status);
            if status.signaled() {
                out.extend_from_slice(b"Terminated (SIG");
                out.extend_from_slice(signals::name(status.term_signal()).as_bytes());
                out.push(b')');
            } else if status.exit_status() != 0 {
                crate::diag::Part::add(&b"Done(".as_slice(), out);
                crate::diag::Part::add(&status.exit_status(), out);
                out.push(b')');
            } else {
                out.extend_from_slice(b"Done");
            }
        }
    }
}

/// The POSIX `jobs` line: "[%d] %c %s %s\n".
fn job_line(jobs: &Jobs, index: usize, with_pid: bool) -> Vec<u8> {
    let job = &jobs.list[index];
    let current = if ranked(jobs, 0) == Some(index) {
        b'+'
    } else if ranked(jobs, 1) == Some(index) {
        b'-'
    } else {
        b' '
    };
    let mut line = Vec::new();
    line.push(b'[');
    crate::diag::Part::add(&job.id, &mut line);
    line.extend_from_slice(b"] ");
    line.push(current);
    line.push(b' ');
    if with_pid {
        crate::diag::Part::add(&job.processes[0].pid, &mut line);
        line.push(b' ');
    }
    describe(job, &mut line);
    line.push(b' ');
    line.extend_from_slice(&job.text);
    line.push(b'\n');
    line
}

/// Takes the terminal back after a foreground job stopped or ended.
fn reclaim_terminal(jobs: &mut Jobs, index: usize, stopped: bool) {
    let _ = termios::tcsetpgrp(jobs.tty_fd, jobs.shell_pgid);
    if stopped {
        jobs.list[index].modes = termios::tcgetattr(jobs.tty_fd).ok();
    }
    if let Some(modes) = &jobs.shell_modes {
        let _ = termios::tcsetattr(jobs.tty_fd, TCSADRAIN, modes);
    }
}

/// Waits for the job at `index`, which owns the terminal, until it ends or stops.
/// A stopped job is kept in the table (`listed`: it was there already; otherwise it
/// gets its number now); an ended one is removed. Returns its status.
fn wait_owned(shell: &mut Shell, index: usize, listed: bool) -> i32 {
    let jobs = &mut shell.jobs;
    while job_state(&jobs.list[index]) == State::Running {
        let job = &mut jobs.list[index];
        match process::waitpid(-job.pgid, WUNTRACED) {
            Err(Errno::EINTR) => continue,
            Err(_) => {
                for process in job.processes.iter_mut() {
                    if process.state != State::Done {
                        process.state = State::Done;
                        process.status = WaitStatus(0);
                    }
                }
                break;
            }
            Ok((pid, status)) => record(job, pid, status),
        }
    }
    let state = job_state(&jobs.list[index]);
    reclaim_terminal(jobs, index, state == State::Stopped);
    let mut status = job_status(shell.options, &jobs.list[index]);
    if state == State::Stopped {
        jobs.sequence += 1;
        jobs.list[index].sequence = jobs.sequence;
        if !listed {
            add_job(jobs, index);
        }
        jobs.list[index].reported = State::Stopped;
        emit(b"\n");
        emit(&job_line(jobs, index, false));
        for process in &jobs.list[index].processes {
            if process.state == State::Stopped {
                status = 128 + process.status.stop_signal();
            }
        }
        return status;
    }
    for process in &jobs.list[index].processes {
        if process.status.signaled() && process.status.term_signal() == SIGINT {
            shell.interrupted = true; // Ctrl-C ends the whole command line
            emit(b"\n");
            break;
        }
    }
    shell.jobs.list.remove(index);
    status
}

fn wait_all(shell: &Shell, pids: &[Pid]) -> i32 {
    let mut status = 0;
    let mut failed = 0;
    for &pid in pids {
        status = wait(pid);
        if status != 0 {
            failed = status;
        }
    }
    if shell.option(OPT_PIPEFAIL) {
        failed
    } else {
        status
    }
}

/// Waits for a foreground pipeline.
pub fn wait_foreground(shell: &mut Shell, pids: &[Pid], pgid: Pid) -> i32 {
    if !shell.jobs.monitor || pgid == 0 {
        return wait_all(shell, pids);
    }
    let text = copy_text(span(&shell.job_source, shell.job_text, shell.job_text_end));
    let mut job = new_job(pids, pgid, &[]);
    job.text = text;
    shell.jobs.list.push(job);
    let index = shell.jobs.list.len() - 1;
    wait_owned(shell, index, false)
}

/// The job's record is made before the fork, so a job that cannot be recorded (the
/// table is full of unfinished jobs) is never started: a job the shell does not know
/// about could never be waited for (PR #28 review).
pub fn reserve(shell: &mut Shell, text: &[u8]) -> Option<Job> {
    poll_jobs(&mut shell.jobs);
    if make_room(&mut shell.jobs).is_err() {
        say!(b"too many unfinished jobs (", JOBS_MAX, b")");
        return None;
    }
    Some(new_job(&[0], 0, text))
}

/// Collects background job status changes; returns how many there have been so far.
pub fn poll(shell: &mut Shell) -> u64 {
    poll_jobs(&mut shell.jobs);
    shell.jobs.changes
}

pub fn started(shell: &mut Shell, mut job: Job, pid: Pid, pgid: Pid) {
    shell.last_background = pid;
    job.processes[0].pid = pid;
    job.pgid = pgid;
    shell.jobs.list.push(job);
    let index = shell.jobs.list.len() - 1;
    add_job(&mut shell.jobs, index);
    if shell.interactive {
        err_raw!(b"[", shell.jobs.list[index].id, b"] ", pid, b"\n");
    }
}

/// Reports jobs that stopped or ended since the last report, writing `before` first
/// if there is any (before a prompt, or while waiting at one with `set -b`); returns
/// how many were reported.
pub fn notify(shell: &mut Shell, before: Option<&[u8]>) -> usize {
    let jobs = &mut shell.jobs;
    let mut reported = 0;
    poll_jobs(jobs);
    let mut index = 0;
    while index < jobs.list.len() {
        let state = job_state(&jobs.list[index]);
        if state != jobs.list[index].reported {
            if state != State::Running {
                if reported == 0 {
                    if let Some(before) = before {
                        emit(before);
                    }
                }
                reported += 1;
                emit(&job_line(jobs, index, false));
            }
            jobs.list[index].reported = state;
            if state == State::Stopped {
                jobs.sequence += 1;
                jobs.list[index].sequence = jobs.sequence;
            }
        }
        if state == State::Done {
            jobs.list.remove(index);
        } else {
            index += 1;
        }
    }
    reported
}

/// A positive decimal number up to 2^31 - 1; 0 if `text` is anything else.
fn number(text: &[u8]) -> i64 {
    let mut value: i64 = 0;
    if text.is_empty() {
        return 0;
    }
    for &c in text {
        if !c.is_ascii_digit() || value > (2147483647 - i64::from(c - b'0')) / 10 {
            return 0;
        }
        value = value * 10 + i64::from(c - b'0');
    }
    value
}

fn contains(haystack: &[u8], needle: &[u8]) -> bool {
    needle.is_empty() || haystack.windows(needle.len()).any(|window| window == needle)
}

/// %N, %%, %+, %-, %PREFIX, %?TEXT; without `%`, a process ID (for `wait`).
fn find_job(jobs: &Jobs, spec: &[u8], builtin: &str) -> Option<usize> {
    if spec.first() != Some(&b'%') {
        let pid = number(spec);
        if pid > 0 {
            return jobs.list.iter().position(|job| job.processes.iter().any(|process| i64::from(process.pid) == pid));
        }
        say!(builtin, b": ", spec, b": not a job or process ID");
        return None;
    }
    let name = &spec[1..];
    let mut found = None;
    if name.is_empty() || name == b"%" || name == b"+" {
        found = ranked(jobs, 0);
    } else if name == b"-" {
        found = ranked(jobs, 1);
    } else if name[0].is_ascii_digit() {
        let id = number(name);
        if id > 0 {
            found = jobs.list.iter().rposition(|job| i64::from(job.id) == id);
        }
    } else {
        let has_question = name[0] == b'?';
        let text = &name[usize::from(has_question)..];
        for (index, job) in jobs.list.iter().enumerate() {
            let matched = if has_question { contains(&job.text, text) } else { job.text.starts_with(text) };
            if !matched {
                continue;
            }
            if found.is_some() {
                say!(builtin, b": ", spec, b": ambiguous job");
                return None;
            }
            found = Some(index);
        }
    }
    if found.is_none() {
        say!(builtin, b": ", spec, b": no such job");
    }
    found
}

/// `jobs [-l | -p] [JOB...]`
pub fn jobs_builtin(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let mut with_pid = false;
    let mut pids_only = false;
    let mut first = 1;
    while first < argv.len() && argv[first].first() == Some(&b'-') && argv[first].len() > 1 {
        let arg = &argv[first];
        if arg == b"--" {
            first += 1;
            break;
        }
        if arg == b"-l" {
            with_pid = true;
        } else if arg == b"-p" {
            pids_only = true;
        } else {
            say!(b"usage: jobs [-l | -p] [JOB...]");
            return 2;
        }
        first += 1;
    }
    let jobs = &mut shell.jobs;
    poll_jobs(jobs);
    let mut status = 0;
    let all = first >= argv.len();
    for job in jobs.list.iter_mut() {
        job.selected = all;
    }
    for spec in &argv[first..] {
        match find_job(jobs, spec, "jobs") {
            None => status = 1,
            Some(index) => jobs.list[index].selected = true,
        }
    }
    for index in 0..jobs.list.len() {
        if !jobs.list[index].selected {
            continue;
        }
        let job = &jobs.list[index];
        if pids_only {
            let pid = if job.pgid != 0 { job.pgid } else { job.processes[0].pid };
            let _ = out!(pid, b"\n");
        } else {
            let _ = crate::diag::stdout(&job_line(jobs, index, with_pid));
        }
        jobs.list[index].reported = job_state(&jobs.list[index]);
    }
    // Finished jobs are forgotten once listed.
    jobs.list.retain(|job| job.reported != State::Done);
    status
}

fn continue_job(job: &mut Job) {
    for process in job.processes.iter_mut() {
        if process.state == State::Stopped {
            process.state = State::Running;
        }
    }
    job.reported = State::Running;
    if let Err(error) = process::kill(-job.pgid, SIGCONT) {
        say!(b"continue job ", job.id, b": ", error);
    }
}

fn operand_job(shell: &mut Shell, argv: &[Vec<u8>], builtin: &str) -> Option<usize> {
    if !shell.jobs.monitor {
        say!(builtin, b": no job control");
        return None;
    }
    if argv.len() > 2 {
        say!(b"usage: ", builtin, b" [JOB]");
        return None;
    }
    poll_jobs(&mut shell.jobs);
    let spec: &[u8] = argv.get(1).map_or(b"%%", |spec| spec);
    find_job(&shell.jobs, spec, builtin)
}

/// `fg [JOB]`: continue a job in the foreground and wait for it.
pub fn fg(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let Some(index) = operand_job(shell, argv, "fg") else {
        return 1;
    };
    let jobs = &mut shell.jobs;
    if job_state(&jobs.list[index]) == State::Done {
        say!(b"fg: job ", jobs.list[index].id, b" has ended");
        let status = job_status(shell.options, &jobs.list[index]);
        jobs.list.remove(index);
        return status;
    }
    // The job owns the terminal before its name is shown, so a Ctrl-C typed after
    // seeing it reaches the job.
    if let Err(error) = termios::tcsetpgrp(jobs.tty_fd, jobs.list[index].pgid) {
        say!(b"fg: ", error);
        return 1;
    }
    let _ = out!(jobs.list[index].text, b"\n");
    let _ = flush_stdout();
    if let Some(modes) = &jobs.list[index].modes {
        let _ = termios::tcsetattr(jobs.tty_fd, TCSADRAIN, modes);
    }
    continue_job(&mut jobs.list[index]);
    wait_owned(shell, index, true)
}

/// `bg [JOB]`: continue a stopped job in the background.
pub fn bg(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let Some(index) = operand_job(shell, argv, "bg") else {
        return 1;
    };
    let jobs = &mut shell.jobs;
    if job_state(&jobs.list[index]) == State::Done {
        say!(b"bg: job ", jobs.list[index].id, b" has ended");
        return 1;
    }
    jobs.sequence += 1;
    jobs.list[index].sequence = jobs.sequence;
    continue_job(&mut jobs.list[index]);
    let _ = out!(b"[", jobs.list[index].id, b"] ", jobs.list[index].text, b" &\n");
    0
}

/// `wait [JOB | PID...]`: waits for the jobs to end. Returns the status of the last
/// operand (127 if it is unknown), or 0 without operands. A trapped signal, or
/// Ctrl-C in an interactive shell, interrupts the wait with 128 + the signal number;
/// the trap then runs after `wait` returns.
pub fn wait_builtin(shell: &mut Shell, argv: &[Vec<u8>]) -> i32 {
    let fd = signals::fd(shell); // blocks SIGCHLD before the first check
    if fd < 0 {
        return 1;
    }
    let first = if argv.get(1).is_some_and(|arg| arg == b"--") { 2 } else { 1 };
    let mut status = 0;
    let mut operand = first;
    loop {
        poll_jobs(&mut shell.jobs);
        let mut remaining = false;
        if first >= argv.len() {
            remaining = shell.jobs.list.iter().any(|job| job_state(job) != State::Done);
            if !remaining {
                shell.jobs.list.clear();
                return 0;
            }
        } else {
            // Operands are handled in order; each finished one sets the status.
            while operand < argv.len() {
                let spec = &argv[operand];
                let numeric = spec.first().is_some_and(|c| *c == b'%' || c.is_ascii_digit());
                let found = if numeric { find_job(&shell.jobs, spec, "wait") } else { None };
                let Some(index) = found else {
                    if !numeric {
                        say!(b"wait: ", spec, b": not a job or process ID");
                    }
                    status = 127;
                    operand += 1;
                    continue;
                };
                if job_state(&shell.jobs.list[index]) != State::Done {
                    remaining = true;
                    break;
                }
                status = job_status(shell.options, &shell.jobs.list[index]);
                shell.jobs.list.remove(index);
                operand += 1;
            }
            if !remaining {
                return status;
            }
        }
        let mut event = [PollFd::new(fd, POLLIN)];
        if let Err(error) = poll::poll(&mut event, -1) {
            if error != Errno::EINTR {
                say!(b"wait: ", error);
                return 1;
            }
        }
        let _ = signals::read(shell);
        let trapped = signals::trap_pending(shell);
        if trapped != 0 {
            return 128 + trapped;
        }
        if signals::take_interrupt(shell) {
            shell.interrupted = true;
            return 128 + SIGINT;
        }
    }
}

