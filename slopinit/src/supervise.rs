//! Service supervision: fork/exec, output pipes, restart policy and stop timeouts
//! (D-019). Every child runs in its own session so a stop can signal its process
//! group.
//!
//! Units are addressed by their index in the table. An index that names no unit is
//! an error, never a panic.

use sloplibc::env;
use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_GETFL, F_SETFL, O_CLOEXEC, O_NONBLOCK, O_RDONLY, O_RDWR};
use sloplibc::fs;
use sloplibc::poll::{self, PollFd, POLLIN};
use sloplibc::process::{self, Pid, WaitStatus, WNOHANG};
use sloplibc::signal::{self, SigSet, SIGKILL, SIGTERM, SIG_SETMASK};

use crate::logfwd::{self, slog};
use crate::service::{
    Console, RestartPolicy, Service, ServiceState, ServiceTable, ServiceType, LINE_MAX, MAX_SERVICES,
    NAME_MAX,
};
use crate::text::{put, Text};
use crate::util::{now_ms, sleep_ms};

/// Failure of a supervision step. The reason has been logged where it happened.
pub struct Failed;

/// One of a service's two output streams.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Stream {
    Out,
    Err,
}

impl Stream {
    /// The stream's name in a journal record.
    fn label(self) -> &'static [u8] {
        match self {
            Stream::Out => b"out",
            Stream::Err => b"err",
        }
    }
}

/// The read end of the unit's pipe for `stream`, or -1.
pub fn pipe_fd(svc: &Service, stream: Stream) -> Fd {
    match stream {
        Stream::Out => svc.out_fd,
        Stream::Err => svc.err_fd,
    }
}

fn close_pipe(svc: &mut Service, stream: Stream) {
    let fd = match stream {
        Stream::Out => &mut svc.out_fd,
        Stream::Err => &mut svc.err_fd,
    };
    if *fd >= 0 {
        let _ = fd::close(*fd);
        *fd = -1;
    }
}

/// Sends one piece of service output to the journal and, for `console = yes`, to
/// the console with the unit's name in front.
fn emit(name: &Text<NAME_MAX>, pid: Pid, console: Console, stream: Stream, data: &[u8]) {
    if data.is_empty() {
        return;
    }
    logfwd::record(name.as_bytes(), pid, stream.label(), data);
    if console != Console::No {
        let mut prefix = Text::<{ NAME_MAX + 4 }>::new();
        put!(prefix, "[", name, "] ");
        let _ = fd::write_all(fd::STDOUT, prefix.as_bytes());
        let _ = fd::write_all(fd::STDOUT, data);
    }
}

/// Emits the unfinished line of `stream`, if there is one.
fn flush_line(svc: &mut Service, stream: Stream) {
    let (line, used) = match stream {
        Stream::Out => (&svc.out_line, &mut svc.out_len),
        Stream::Err => (&svc.err_line, &mut svc.err_len),
    };
    emit(&svc.name, svc.pid, svc.console, stream, line.get(..*used).unwrap_or(&[]));
    *used = 0;
}

/// Splits service output into lines: a record is emitted at each newline, or when
/// `LINE_MAX` bytes have arrived without one.
fn feed(svc: &mut Service, stream: Stream, data: &[u8]) {
    for &byte in data {
        let (line, used) = match stream {
            Stream::Out => (&mut svc.out_line, &mut svc.out_len),
            Stream::Err => (&mut svc.err_line, &mut svc.err_len),
        };
        if let Some(slot) = line.get_mut(*used) {
            *slot = byte;
            *used = used.saturating_add(1);
        }
        if byte == b'\n' || *used >= LINE_MAX {
            flush_line(svc, stream);
        }
    }
}

/// Reads what the pipe holds, at most `max_chunks` reads (0: no limit). The pipe is
/// closed at end of file or on an error.
fn read_one(svc: &mut Service, stream: Stream, max_chunks: u32) {
    let mut buffer = [0u8; 1024];
    let mut chunks = 0u32;

    loop {
        let fd = pipe_fd(svc, stream);
        if fd < 0 || (max_chunks != 0 && chunks >= max_chunks) {
            return;
        }
        match fd::read(fd, &mut buffer) {
            Ok(got) if got > 0 => {
                feed(svc, stream, buffer.get(..got).unwrap_or(&[]));
                chunks = chunks.saturating_add(1);
            }
            Err(Errno::EINTR) => {}
            Err(Errno::EAGAIN) => return,
            _ => close_pipe(svc, stream),
        }
    }
}

/// Drains both output pipes of a unit.
pub fn read_output(svc: &mut Service) {
    // Bounded: a writer that never pauses must not starve the main poll loop.
    read_one(svc, Stream::Out, 16);
    read_one(svc, Stream::Err, 16);
}

/// Emits buffered partial lines and closes the pipes after the child exits.
fn close_output(svc: &mut Service) {
    read_one(svc, Stream::Out, 256);
    read_one(svc, Stream::Err, 256);
    flush_line(svc, Stream::Out);
    flush_line(svc, Stream::Err);
    close_pipe(svc, Stream::Out);
    close_pipe(svc, Stream::Err);
}

/// Creates a close-on-exec pipe whose read end is non-blocking; returns
/// `[read end, write end]`.
fn make_pipe() -> Result<[Fd; 2], Errno> {
    let [read_end, write_end] = fd::pipe2(O_CLOEXEC)?;
    let nonblocking = fd::fcntl(read_end, F_GETFL, 0)
        .and_then(|flags| fd::fcntl(read_end, F_SETFL, flags | O_NONBLOCK));
    if let Err(error) = nonblocking {
        let _ = fd::close(read_end);
        let _ = fd::close(write_end);
        return Err(error);
    }
    Ok([read_end, write_end])
}

// ---------------------------------------------------------------------------
// The child side of fork. Nothing here returns to the supervisor's code: every path
// ends in execve or _exit.

/// Opens the tty behind the console. Linux never makes /dev/console itself a
/// controlling terminal (it is opened as if O_NOCTTY), so open the active console
/// device named in /sys/class/tty/console/active (the last entry is the primary one,
/// e.g. "ttyS0"). Falls back to /dev/console, which works without job-control
/// signals.
fn open_console_tty() -> Result<Fd, Errno> {
    if let Ok(fd) = fd::open(b"/sys/class/tty/console/active", O_RDONLY | O_CLOEXEC, 0) {
        let mut active = [0u8; 127];
        let got = fd::read(fd, &mut active);
        let closed = fd::close(fd);

        if let (Ok(got), Ok(())) = (got, closed) {
            let text = active.get(..got).unwrap_or(&[]);
            let end = text
                .iter()
                .rposition(|&c| c != b'\n' && c != b' ')
                .map_or(0, |last| last.saturating_add(1));
            let text = text.get(..end).unwrap_or(&[]);
            let start = text.iter().rposition(|&c| c == b' ').map_or(0, |space| space.saturating_add(1));
            let name = text.get(start..).unwrap_or(&[]);

            if !name.is_empty() && name.iter().all(u8::is_ascii_alphanumeric) {
                let mut path = Text::<160>::new();
                put!(path, "/dev/", name);
                if let Ok(tty) = fd::open(path.as_bytes(), O_RDWR, 0) {
                    return Ok(tty);
                }
            }
        }
    }
    fd::open(b"/dev/console", O_RDWR, 0)
}

fn child_fail(svc: &Service, what: &str, error: Errno) -> ! {
    let mut message = Text::<512>::new();
    put!(message, "slopinit: ", svc.name, ": ", what, " failed: errno ", error.raw(), "\n");
    let _ = fd::write_all(fd::STDERR, message.as_bytes());
    process::_exit(127)
}

/// Unblocks every signal: the supervisor's mask must not leak into the service.
fn child_reset_signals(svc: &Service) {
    if let Err(error) = signal::sigprocmask(SIG_SETMASK, Some(&SigSet::empty())) {
        child_fail(svc, "sigprocmask", error);
    }
}

/// Makes `fd` the child's descriptor `target`.
fn child_dup(svc: &Service, fd: Fd, target: Fd, what: &str) {
    if let Err(error) = fd::dup2(fd, target) {
        child_fail(svc, what, error);
    }
}

/// Closes a descriptor that has served its purpose, unless it is a standard one.
fn child_close(svc: &Service, fd: Fd, what: &str) {
    if fd > 2 {
        if let Err(error) = fd::close(fd) {
            child_fail(svc, what, error);
        }
    }
}

/// Changes to the unit's working directory and runs its program.
fn child_run(svc: &Service) -> ! {
    if svc.workdir.as_bytes() != b"/" {
        if let Err(error) = fs::chdir(svc.workdir.as_bytes()) {
            child_fail(svc, "chdir", error);
        }
    }
    let argv = svc.argv();
    // SAFETY: `argv` is a NULL-terminated array of pointers to the unit's
    // NUL-terminated strings, which nothing changes before the call; the environment
    // array is the process's own.
    let error = unsafe { process::execve_raw(svc.exec.as_bytes(), argv.as_ptr(), env::environ()) };
    child_fail(svc, "exec", error)
}

/// Child side of a `console = interactive` unit: fds 0-2 are the console's tty. The
/// child becomes a new session leader, and PID 1 opened the console with O_NOCTTY,
/// so opening the tty here without O_NOCTTY makes it this session's controlling
/// terminal: Ctrl-C reaches the service, never PID 1.
fn child_exec_interactive(svc: &Service) -> ! {
    if let Err(error) = process::setsid() {
        child_fail(svc, "setsid", error);
    }
    child_reset_signals(svc);
    let console = match open_console_tty() {
        Ok(console) => console,
        Err(error) => child_fail(svc, "open the console", error),
    };
    child_dup(svc, console, 0, "dup2 console stdin");
    child_dup(svc, console, 1, "dup2 console stdout");
    child_dup(svc, console, 2, "dup2 console stderr");
    child_close(svc, console, "close console");
    child_run(svc)
}

/// Child side of every other unit: stdin is /dev/null, stdout and stderr are the
/// pipes the supervisor reads. `out_read` is the supervisor's end of the stdout pipe.
fn child_exec(svc: &Service, out_read: Fd, out_write: Fd, err_write: Fd) -> ! {
    if process::setsid().is_err() {
        if let Err(error) = process::setpgid(0, 0) {
            child_fail(svc, "setsid/setpgid", error);
        }
    }
    child_reset_signals(svc);
    let null = match fd::open(b"/dev/null", O_RDONLY | O_CLOEXEC, 0) {
        Ok(null) => null,
        Err(error) => child_fail(svc, "open /dev/null", error),
    };
    child_dup(svc, null, 0, "dup2 stdin");
    child_close(svc, null, "close /dev/null");
    child_dup(svc, out_write, 1, "dup2 stdout");
    child_dup(svc, err_write, 2, "dup2 stderr");
    child_close(svc, out_read, "close stdin pipe");
    child_close(svc, out_write, "close stdout pipe");
    child_close(svc, err_write, "close stderr pipe");
    child_run(svc)
}

// ---------------------------------------------------------------------------
// The supervisor.

/// Records the end of a unit's process and decides what happens next.
fn finish_service(svc: &mut Service, status: WaitStatus, shutting_down: bool) {
    let clean = status.exited() && status.exit_status() == 0;
    let outcome = if clean { "exited" } else { "failed" };

    close_output(svc);
    svc.pid = 0;
    svc.exit_status = status.0;
    if svc.kind == ServiceType::Oneshot {
        svc.state = if clean { ServiceState::Exited } else { ServiceState::Failed };
        slog!("slopinit: ", svc.name, " ", outcome, " (status ", status.0, ")\n");
        return;
    }
    if shutting_down || svc.manual_stop {
        svc.state = ServiceState::Stopped;
        slog!("slopinit: ", svc.name, " stopped\n");
        return;
    }
    if svc.restart == RestartPolicy::Always || (svc.restart == RestartPolicy::OnFailure && !clean) {
        // Exponential backoff: the delay doubles with each attempt, up to 16 times
        // the configured delay and never more than 30 seconds.
        let shift = svc.restart_attempts.min(4);
        let delay = (u64::from(svc.restart_delay_ms) << shift).min(30000);

        svc.state = ServiceState::Restarting;
        svc.restart_at_ms = now_ms().saturating_add(delay);
        svc.restart_attempts = svc.restart_attempts.wrapping_add(1);
        slog!("slopinit: ", svc.name, " exited (status ", status.0, "), restarting in ", delay, " ms\n");
        return;
    }
    svc.state = if clean { ServiceState::Exited } else { ServiceState::Failed };
    slog!("slopinit: ", svc.name, " ", outcome, " (status ", status.0, ")\n");
}

/// Reaps every child that has ended and updates its unit; children of no unit are
/// logged as orphans.
pub fn reap(table: &mut ServiceTable, shutting_down: bool) {
    loop {
        match process::waitpid(-1, WNOHANG) {
            // No child is ready.
            Ok((0, _)) => return,
            Ok((pid, status)) => {
                let count = table.count;
                match table.services.iter_mut().take(count).find(|svc| svc.pid == pid) {
                    Some(svc) => finish_service(svc, status, shutting_down),
                    None => slog!("slopinit: reaped orphan pid ", pid, " (status ", status.0, ")\n"),
                }
            }
            Err(Errno::EINTR) => {}
            // ECHILD: there are no children.
            Err(_) => return,
        }
    }
}

/// Drains every ready service pipe, waiting up to `timeout_ms` for one. Used while a
/// oneshot is waited for, so another service that fills a pipe does not stall
/// (Stage 3 #8).
fn drain_all_outputs(table: &mut ServiceTable, timeout_ms: i32) {
    let mut fds = [PollFd::new(-1, 0); MAX_SERVICES * 2];
    let mut sources = [(0usize, Stream::Out); MAX_SERVICES * 2];
    let mut count = 0usize;

    for (index, svc) in table.units().iter().enumerate() {
        for stream in [Stream::Out, Stream::Err] {
            let fd = pipe_fd(svc, stream);
            if fd < 0 {
                continue;
            }
            if let (Some(pollfd), Some(source)) = (fds.get_mut(count), sources.get_mut(count)) {
                *pollfd = PollFd::new(fd, POLLIN);
                *source = (index, stream);
                count = count.saturating_add(1);
            }
        }
    }
    let Some(watched) = fds.get_mut(..count) else { return };
    match poll::poll(watched, timeout_ms) {
        Ok(0) | Err(Errno::EINTR) => return,
        Ok(_) => {}
        Err(error) => {
            slog!("slopinit: poll while draining service output failed: errno ", error.raw(), "\n");
            return;
        }
    }
    for (pollfd, (index, stream)) in fds.iter().zip(sources).take(count) {
        if pollfd.revents == 0 {
            continue;
        }
        if let Some(svc) = table.services.get_mut(index) {
            // The pipe may have been closed since poll looked at it.
            if pipe_fd(svc, stream) == pollfd.fd {
                read_output(svc);
            }
        }
    }
}

/// True while the unit at `index` has a process.
fn has_process(table: &ServiceTable, index: usize) -> bool {
    table.services.get(index).is_some_and(|svc| svc.pid > 0)
}

/// Signals the unit's process group, or just its process if that fails.
fn signal_service(svc: &Service, sig: i32) {
    if svc.pid <= 0 {
        return;
    }
    if process::kill(svc.pid.wrapping_neg(), sig).is_err() {
        let _ = process::kill(svc.pid, sig);
    }
}

/// Waits for a oneshot without stopping supervision: drains every service's output
/// and reaps children. A oneshot gets `start_timeout_ms` to finish; a hung one is
/// killed and counts as failed.
fn wait_oneshot_child(table: &mut ServiceTable, index: usize) -> Result<(), Failed> {
    let Some(svc) = table.services.get(index) else { return Err(Failed) };
    let timeout_ms = svc.start_timeout_ms;
    // 0 means no deadline.
    let deadline = if timeout_ms != 0 { svc.start_time_ms.saturating_add(u64::from(timeout_ms)) } else { 0 };

    while has_process(table, index) {
        let now = now_ms();

        if deadline != 0 && now >= deadline {
            let kill_deadline = now.saturating_add(2000);

            if let Some(svc) = table.services.get(index) {
                slog!("slopinit: ", svc.name, ": start timed out after ", timeout_ms, " ms, killing\n");
                signal_service(svc, SIGKILL);
            }
            while has_process(table, index) && now_ms() < kill_deadline {
                drain_all_outputs(table, 50);
                reap(table, false);
                logfwd::flush();
            }
            if has_process(table, index) {
                if let Some(svc) = table.services.get_mut(index) {
                    svc.state = ServiceState::Failed;
                    slog!("slopinit: ", svc.name, ": still running after the timeout kill\n");
                }
            }
            return Err(Failed);
        }
        drain_all_outputs(table, 100);
        reap(table, false);
        logfwd::flush();
    }
    Ok(())
}

/// Starts the unit at `index`. With `wait_oneshot`, a oneshot is waited for before
/// returning. A unit that is already running is left alone.
pub fn start(table: &mut ServiceTable, index: usize, wait_oneshot: bool) -> Result<(), Failed> {
    let Some(svc) = table.services.get_mut(index) else { return Err(Failed) };
    // An interactive unit talks to the console directly: no pipes, nothing to forward.
    let interactive = svc.console == Console::Interactive;
    let (mut out_read, mut out_write, mut err_read, mut err_write) = (-1, -1, -1, -1);

    if svc.config_error || svc.cycle {
        return Err(Failed);
    }
    if svc.pid > 0 {
        return Ok(());
    }
    if !interactive {
        match make_pipe() {
            Ok([read_end, write_end]) => (out_read, out_write) = (read_end, write_end),
            Err(error) => {
                svc.state = ServiceState::Failed;
                slog!("slopinit: ", svc.name, ": cannot create stdout pipe (errno ", error.raw(), ")\n");
                return Err(Failed);
            }
        }
        match make_pipe() {
            Ok([read_end, write_end]) => (err_read, err_write) = (read_end, write_end),
            Err(error) => {
                let _ = fd::close(out_read);
                let _ = fd::close(out_write);
                svc.state = ServiceState::Failed;
                slog!("slopinit: ", svc.name, ": cannot create stderr pipe (errno ", error.raw(), ")\n");
                return Err(Failed);
            }
        }
    }

    let forked = process::fork();
    if let Ok(0) = forked {
        if interactive {
            child_exec_interactive(svc)
        } else {
            child_exec(svc, out_read, out_write, err_write)
        }
    }
    // The supervisor keeps only the read ends.
    for fd in [out_write, err_write] {
        if fd >= 0 {
            let _ = fd::close(fd);
        }
    }
    let pid = match forked {
        Ok(pid) => pid,
        Err(error) => {
            for fd in [out_read, err_read] {
                if fd >= 0 {
                    let _ = fd::close(fd);
                }
            }
            svc.state = ServiceState::Failed;
            slog!("slopinit: ", svc.name, ": fork failed (errno ", error.raw(), ")\n");
            return Err(Failed);
        }
    };

    let oneshot = svc.kind == ServiceType::Oneshot;
    svc.pid = pid;
    svc.out_fd = out_read;
    svc.err_fd = err_read;
    svc.exit_status = 0;
    svc.manual_stop = false;
    svc.out_len = 0;
    svc.err_len = 0;
    svc.start_time_ms = now_ms();
    svc.state = if oneshot { ServiceState::Starting } else { ServiceState::Running };
    slog!("slopinit: started ", svc.name, " (pid ", pid, ")\n");

    if oneshot && wait_oneshot {
        wait_oneshot_child(table, index)?;
    }
    Ok(())
}

/// Reaps children for up to `timeout_ms`, until the unit's process is gone.
fn wait_for_exit(table: &mut ServiceTable, index: usize, timeout_ms: u64) {
    let deadline = now_ms().saturating_add(timeout_ms);

    while has_process(table, index) && now_ms() < deadline {
        reap(table, false);
        if has_process(table, index) {
            sleep_ms(10);
        }
    }
}

/// Stops the unit at `index`: SIGTERM, up to `stop_timeout` of waiting, then SIGKILL.
/// Succeeds when the process is gone. The caller is responsible for dependent units.
pub fn stop(table: &mut ServiceTable, index: usize) -> Result<(), Failed> {
    let Some(svc) = table.services.get_mut(index) else { return Err(Failed) };
    if svc.pid <= 0 {
        svc.state = ServiceState::Stopped;
        return Ok(());
    }
    let stop_timeout_ms = svc.stop_timeout_ms;
    svc.manual_stop = true;
    svc.state = ServiceState::Stopping;
    slog!("slopinit: stopping ", svc.name, " (pid ", svc.pid, ")\n");
    signal_service(svc, SIGTERM);
    wait_for_exit(table, index, u64::from(stop_timeout_ms));
    if !has_process(table, index) {
        return Ok(());
    }

    if let Some(svc) = table.services.get(index) {
        slog!("slopinit: ", svc.name, " did not stop, sending SIGKILL\n");
        signal_service(svc, SIGKILL);
    }
    wait_for_exit(table, index, 2000);
    if has_process(table, index) {
        if let Some(svc) = table.services.get(index) {
            slog!("slopinit: ", svc.name, " is still present after SIGKILL\n");
        }
        return Err(Failed);
    }
    Ok(())
}

/// True when the unit completed successfully or is running (what `requires` asks
/// for).
pub fn satisfies(svc: &Service) -> bool {
    svc.state == ServiceState::Running
        || (svc.kind == ServiceType::Oneshot && svc.state == ServiceState::Exited)
}

/// The first unit that the unit at `index` requires and that is unknown or does not
/// satisfy the requirement.
fn first_missing_requirement(table: &ServiceTable, index: usize) -> Option<Text<NAME_MAX>> {
    let svc = table.services.get(index)?;
    let missing = svc.requires.iter().find(|dep| {
        !table.find(dep).and_then(|dep_index| table.services.get(dep_index)).is_some_and(satisfies)
    })?;
    let mut name = Text::new();
    name.set(missing);
    Some(name)
}

/// Starts units whose restart timer expired.
pub fn timers(table: &mut ServiceTable, shutting_down: bool) {
    let now = now_ms();

    for index in 0..table.count {
        let Some(svc) = table.services.get(index) else { break };
        if svc.state != ServiceState::Restarting || shutting_down || now < svc.restart_at_ms {
            continue;
        }
        if first_missing_requirement(table, index).is_some() {
            if let Some(svc) = table.services.get_mut(index) {
                svc.state = ServiceState::Failed;
                svc.manual_stop = true;
                slog!("slopinit: ", svc.name, ": not restarting, a required unit is down\n");
            }
            continue;
        }
        if start(table, index, false).is_err() {
            if let Some(svc) = table.services.get_mut(index) {
                svc.state = ServiceState::Failed;
            }
        }
    }
}

/// Starts every unit the unit at `index` requires that is not up yet.
fn start_requirements(table: &mut ServiceTable, index: usize, depth: usize) -> Result<(), Failed> {
    let mut position = 0usize;

    // The table changes while requirements start, so each name is looked up afresh.
    while let Some(dep) = table.services.get(index).and_then(|svc| svc.requires.get(position)) {
        let Some(dep_index) = table.find(dep) else { return Err(Failed) };
        position = position.saturating_add(1);
        if table.services.get(dep_index).is_some_and(satisfies) {
            continue;
        }
        start_unit_at_depth(table, dep_index, true, depth.saturating_add(1))?;
    }
    Ok(())
}

fn start_unit_at_depth(
    table: &mut ServiceTable,
    index: usize,
    with_requires: bool,
    depth: usize,
) -> Result<(), Failed> {
    let Some(svc) = table.units().get(index) else { return Err(Failed) };
    // A chain of requirements is never longer than the table (cycles are rejected
    // when the units are ordered); the limit keeps the recursion bounded regardless.
    if svc.config_error || svc.cycle || depth > MAX_SERVICES {
        return Err(Failed);
    }
    if svc.pid > 0 || svc.state == ServiceState::Running {
        return Ok(());
    }
    if with_requires && start_requirements(table, index, depth).is_err() {
        if let Some(svc) = table.services.get_mut(index) {
            svc.state = ServiceState::Failed;
            slog!("slopinit: ", svc.name, ": a required unit is not available\n");
        }
        return Err(Failed);
    }
    let Some(svc) = table.services.get_mut(index) else { return Err(Failed) };
    let oneshot = svc.kind == ServiceType::Oneshot;
    if !satisfies(svc) {
        if let Some(missing) = first_missing_requirement(table, index) {
            if let Some(svc) = table.services.get_mut(index) {
                svc.state = ServiceState::Failed;
                slog!("slopinit: ", svc.name, ": required unit '", missing, "' is not running\n");
            }
            return Err(Failed);
        }
    }
    if let Some(svc) = table.services.get_mut(index) {
        svc.restart_attempts = 0;
    }
    start(table, index, oneshot)
}

/// Starts the unit at `index`; with `with_requires`, first the units it requires,
/// recursively.
pub fn start_unit(table: &mut ServiceTable, index: usize, with_requires: bool) -> Result<(), Failed> {
    start_unit_at_depth(table, index, with_requires, 0)
}

/// Starts every enabled unit in the given topological order. Returns the number of
/// units that could not start.
pub fn start_enabled(table: &mut ServiceTable, order: &[usize]) -> usize {
    let mut failures = 0usize;

    for &index in order {
        let Some(svc) = table.services.get(index) else { continue };
        if !svc.enabled {
            continue;
        }
        if svc.config_error || svc.cycle {
            failures = failures.saturating_add(1);
            continue;
        }
        let oneshot = svc.kind == ServiceType::Oneshot;
        if first_missing_requirement(table, index).is_some() {
            if let Some(svc) = table.services.get_mut(index) {
                svc.state = ServiceState::Failed;
                slog!("slopinit: ", svc.name, ": required unit did not start\n");
            }
            failures = failures.saturating_add(1);
            continue;
        }
        if start(table, index, oneshot).is_err() {
            failures = failures.saturating_add(1);
        }
    }
    failures
}

/// Stops every active unit that requires the unit at `index`, deepest dependents
/// first.
fn stop_dependents(table: &mut ServiceTable, index: usize, depth: usize) -> Result<(), Failed> {
    if depth > MAX_SERVICES {
        return Err(Failed);
    }
    for dependent in 0..table.count {
        let (Some(svc), Some(target)) = (table.services.get(dependent), table.services.get(index)) else {
            break;
        };
        let idle = svc.pid <= 0
            && matches!(svc.state, ServiceState::Stopped | ServiceState::Exited | ServiceState::Failed);
        if idle || !svc.requires.contains(target.name.as_bytes()) {
            continue;
        }
        stop_dependents(table, dependent, depth.saturating_add(1))?;
        stop(table, dependent)?;
    }
    Ok(())
}

/// Stops the unit at `index` and every unit that requires it, in reverse dependency
/// order.
pub fn stop_unit(table: &mut ServiceTable, index: usize) -> Result<(), Failed> {
    if index >= table.count {
        return Err(Failed);
    }
    stop_dependents(table, index, 0)?;
    stop(table, index)
}

/// Stops all units in reverse topological order for shutdown.
pub fn stop_all(table: &mut ServiceTable, order: &[usize]) {
    for &index in order.iter().rev() {
        let Some(svc) = table.services.get_mut(index) else { continue };
        svc.manual_stop = true;
        if svc.pid > 0 || matches!(svc.state, ServiceState::Running | ServiceState::Starting) {
            let _ = stop(table, index);
        }
    }
}
