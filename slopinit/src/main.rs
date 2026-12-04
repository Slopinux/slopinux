//! slopinit: PID 1 (D-019). Mounts the kernel filesystems, opens the console,
//! supervises enabled service units, forwards their output to sloplogd and serves the
//! control socket. It never exits: shutdown ends in reboot(2).
//!
//! PID 1 must never die (a dying PID 1 panics the kernel), so this program does not
//! panic on any input: unit files, control requests and child statuses are handled
//! with fixed-size buffers, checked arithmetic and `get` instead of indexing, and it
//! does not allocate after boot (D-047). Messages are built with `text::put!`, not
//! `core::fmt`.

#![no_std]
#![no_main]

mod control;
mod logfwd;
mod protocol;
mod service;
mod supervise;
mod text;
mod util;

use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, F_DUPFD, O_NOCTTY, O_RDWR};
use sloplibc::fs::{self, MS_NODEV, MS_NOEXEC, MS_NOSUID, S_IFCHR};
use sloplibc::global::Global;
use sloplibc::poll::{self, PollFd, POLLIN};
use sloplibc::process;
use sloplibc::signal::{self, SigSet, SFD_CLOEXEC, SFD_NONBLOCK, SIGCHLD, SIGHUP, SIGINT, SIGTERM, SIG_BLOCK};
use sloplibc::sys::{self, REBOOT_POWER_OFF, REBOOT_RESTART};
use sloplibc::time::{self, Timespec};
use sloplibc::env;

use control::{Control, Shutdown, CONTROL_CLIENTS};
use logfwd::slog;
use service::{ServiceState, ServiceTable, MAX_SERVICES};
use supervise::Stream;

const SERVICES_AVAILABLE: &[u8] = b"/etc/slop/services/available";
const SERVICES_ENABLED: &[u8] = b"/etc/slop/services/enabled";

/// The unit table is about a megabyte: it lives in `.bss`, not on the stack.
static TABLE: Global<ServiceTable> = Global::new(ServiceTable::EMPTY);

sloplibc::entry!(main);

fn main() -> i32 {
    // Nothing else borrows the table, so this always runs; `boot` never returns.
    let _ = TABLE.try_with(boot);
    // Unreachable in practice. PID 1 must not exit, whatever happened.
    loop {
        sleep_seconds(1);
    }
}

/// Everything PID 1 owns besides the unit table.
struct Init {
    /// Units in start order (indexes into the table); `order_count` are valid.
    order: [usize; MAX_SERVICES],
    order_count: usize,
    /// The signalfd for SIGCHLD, SIGTERM, SIGINT and SIGHUP, or -1.
    signal_fd: Fd,
    control: Control,
    /// The control socket, or -1.
    control_socket: Fd,
    shutting_down: bool,
}

fn sleep_seconds(seconds: u32) {
    let _ = time::nanosleep(&Timespec { tv_sec: i64::from(seconds), tv_nsec: 0 });
}

fn ensure_dir(path: &[u8], mode: u32) {
    match fs::mkdir(path, mode) {
        Ok(()) | Err(Errno::EEXIST) => {}
        Err(error) => slog!("slopinit: mkdir ", path, " failed: errno ", error.raw(), "\n"),
    }
}

fn mount_one(source: &[u8], target: &[u8], fstype: &[u8], flags: u64) {
    ensure_dir(target, 0o755);
    match fs::mount(source, target, fstype, flags, None) {
        Ok(()) => {}
        Err(Errno::EBUSY) => slog!("slopinit: ", target, " is already mounted\n"),
        Err(error) => slog!("slopinit: mount ", target, " (", fstype, ") failed: errno ", error.raw(), "\n"),
    }
}

/// Makes the console descriptors 0, 1 and 2, creating /dev/console if devtmpfs did
/// not provide it.
fn setup_console() {
    if fs::stat(b"/dev/console").is_err() {
        match fs::mknod(b"/dev/console", S_IFCHR | 0o600, fs::makedev(5, 1)) {
            Ok(()) | Err(Errno::EEXIST) => {}
            Err(error) => slog!("slopinit: mknod /dev/console failed: errno ", error.raw(), "\n"),
        }
    }
    let opened = fd::open(b"/dev/console", O_RDWR | O_NOCTTY, 0)
        .or_else(|_| fd::open(b"/dev/ttyS0", O_RDWR | O_NOCTTY, 0));
    let mut console = match opened {
        Ok(console) => console,
        Err(error) => {
            slog!("slopinit: no console: errno ", error.raw(), "\n");
            return;
        }
    };
    if console <= 2 {
        // Move it above the standard descriptors so that the dup2 calls below cannot
        // close it.
        match fd::fcntl(console, F_DUPFD, 3) {
            Ok(copy) => {
                let _ = fd::close(console);
                console = copy;
            }
            Err(error) => {
                slog!("slopinit: cannot move the console fd: errno ", error.raw(), "\n");
                return;
            }
        }
    }
    for (target, what) in [(0, "stdin"), (1, "stdout"), (2, "stderr")] {
        if let Err(error) = fd::dup2(console, target) {
            slog!("slopinit: dup2 console ", what, " failed: errno ", error.raw(), "\n");
        }
    }
    if let Err(error) = fd::close(console) {
        slog!("slopinit: close console failed: errno ", error.raw(), "\n");
    }
}

/// The environment every service inherits.
fn set_environment() {
    const ENTRIES: [(&[u8], &[u8]); 6] = [
        (b"PATH", b"/bin"),
        (b"HOME", b"/root"),
        (b"USER", b"root"),
        (b"SHELL", b"/bin/slopsh"),
        (b"TERM", b"linux"),
        (b"PWD", b"/"),
    ];
    for (name, value) in ENTRIES {
        if let Err(error) = env::set(name, value, true) {
            slog!("slopinit: setenv ", name, " failed: errno ", error.raw(), "\n");
        }
    }
}

/// Blocks the signals PID 1 handles and returns a signalfd for them, or -1.
fn setup_signals() -> Fd {
    let mut set = SigSet::empty();
    for signum in [SIGCHLD, SIGTERM, SIGINT, SIGHUP] {
        let _ = set.add(signum);
    }
    if let Err(error) = signal::sigprocmask(SIG_BLOCK, Some(&set)) {
        slog!("slopinit: sigprocmask failed: errno ", error.raw(), "\n");
        return -1;
    }
    match signal::signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK) {
        Ok(fd) => fd,
        Err(error) => {
            slog!("slopinit: signalfd failed: errno ", error.raw(), "\n");
            -1
        }
    }
}

fn log_load_errors(table: &ServiceTable) {
    if table.log.errors != 0 {
        slog!(
            "slopinit: ",
            table.log.errors,
            " service configuration error(s); last: ",
            table.log.last_error,
            "\n"
        );
    }
}

fn boot(table: &mut ServiceTable) {
    logfwd::init();
    let _ = fs::umask(0o022);
    slog!("slopinit: boot (pid ", process::getpid(), ")\n");
    ensure_dir(b"/proc", 0o755);
    ensure_dir(b"/sys", 0o755);
    ensure_dir(b"/dev", 0o755);
    ensure_dir(b"/run", 0o755);
    ensure_dir(b"/tmp", 0o1777);
    mount_one(b"devtmpfs", b"/dev", b"devtmpfs", MS_NOSUID);
    setup_console();
    mount_one(b"proc", b"/proc", b"proc", MS_NOSUID | MS_NODEV | MS_NOEXEC);
    mount_one(b"sysfs", b"/sys", b"sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC);
    mount_one(b"tmpfs", b"/run", b"tmpfs", MS_NOSUID | MS_NODEV);
    mount_one(b"tmpfs", b"/tmp", b"tmpfs", MS_NOSUID | MS_NODEV);
    if let Err(error) = fs::chmod(b"/tmp", 0o1777) {
        slog!("slopinit: chmod /tmp failed: errno ", error.raw(), "\n");
    }
    set_environment();
    if let Err(error) = fs::chdir(b"/") {
        slog!("slopinit: chdir / failed: errno ", error.raw(), "\n");
    }
    let signal_fd = setup_signals();
    logfwd::flush();

    let _ = table.load(SERVICES_AVAILABLE, SERVICES_ENABLED);
    log_load_errors(table);
    let mut init = Init {
        order: [0; MAX_SERVICES],
        order_count: 0,
        signal_fd,
        control: Control::new(),
        control_socket: -1,
        shutting_down: false,
    };
    init.order_count = table.order(&mut init.order);
    // The errors so far, now including the dependency problems.
    log_load_errors(table);

    init.control_socket = init.control.init().unwrap_or(-1);
    if init.control_socket < 0 {
        slog!("slopinit: control socket unavailable\n");
    }

    let _ = supervise::start_enabled(table, init.order.get(..init.order_count).unwrap_or(&[]));
    slog!("slopinit: boot complete (", table.count, " unit(s))\n");
    supervise_forever(table, &mut init);
}

/// What one entry of the poll set stands for.
#[derive(Clone, Copy)]
enum Source {
    Signals,
    Listener,
    Client,
    Output(usize, Stream),
}

/// Most descriptors the main loop polls: the signalfd, the listener, the control
/// clients and two pipes per unit.
const POLL_MAX: usize = 2 + MAX_SERVICES * 2 + CONTROL_CLIENTS;

/// Appends one descriptor to the poll set (there is always room: see `POLL_MAX`).
fn watch(fds: &mut [PollFd; POLL_MAX], sources: &mut [Source; POLL_MAX], count: &mut usize, fd: Fd, source: Source) {
    if let (Some(pollfd), Some(slot)) = (fds.get_mut(*count), sources.get_mut(*count)) {
        *pollfd = PollFd::new(fd, POLLIN);
        *slot = source;
        *count = count.saturating_add(1);
    }
}

/// The main loop: wait for signals, control requests, service output and restart
/// timers, and act on them. Ends only in `shutdown`.
fn supervise_forever(table: &mut ServiceTable, init: &mut Init) -> ! {
    let mut shutdown_request: Option<Shutdown> = None;

    loop {
        let mut fds = [PollFd::new(-1, 0); POLL_MAX];
        let mut sources = [Source::Signals; POLL_MAX];
        let mut count = 0usize;

        if init.signal_fd >= 0 {
            watch(&mut fds, &mut sources, &mut count, init.signal_fd, Source::Signals);
        }
        if init.control_socket >= 0 {
            watch(&mut fds, &mut sources, &mut count, init.control_socket, Source::Listener);
        }
        for client in init.control.client_fds() {
            watch(&mut fds, &mut sources, &mut count, client, Source::Client);
        }
        for (index, svc) in table.units().iter().enumerate() {
            for stream in [Stream::Out, Stream::Err] {
                let fd = supervise::pipe_fd(svc, stream);
                if fd >= 0 {
                    watch(&mut fds, &mut sources, &mut count, fd, Source::Output(index, stream));
                }
            }
        }

        // Wake up in time for the next restart, and at least every 250 ms.
        let now = util::now_ms();
        let mut timeout: u64 = 250;
        for svc in table.units() {
            if svc.state == ServiceState::Restarting && svc.restart_at_ms > now {
                timeout = timeout.min(svc.restart_at_ms.saturating_sub(now));
            }
        }
        let timeout = i32::try_from(timeout).unwrap_or(250);

        let watched = fds.get_mut(..count).unwrap_or(&mut []);
        match poll::poll(watched, timeout) {
            Ok(_) => {}
            Err(Errno::EINTR) => continue,
            Err(error) => {
                slog!("slopinit: poll failed: errno ", error.raw(), "\n");
                continue;
            }
        }
        for (pollfd, source) in fds.iter().zip(sources).take(count) {
            if pollfd.revents == 0 {
                continue;
            }
            match source {
                Source::Client | Source::Listener => {
                    init.control.handle(table);
                    if let Some(request) = init.control.shutdown_request.take() {
                        shutdown_request = Some(request);
                    }
                }
                Source::Signals => handle_signals(init.signal_fd, &mut shutdown_request),
                Source::Output(index, stream) => {
                    if let Some(svc) = table.services.get_mut(index).filter(|_| index < table.count) {
                        // The pipe may have been closed or replaced since poll looked.
                        if supervise::pipe_fd(svc, stream) == pollfd.fd {
                            supervise::read_output(svc);
                        }
                    }
                }
            }
        }
        supervise::reap(table, init.shutting_down);
        supervise::timers(table, init.shutting_down);
        logfwd::flush();
        if let Some(request) = shutdown_request {
            shutdown(table, init, request);
        }
    }
}

/// Reads every pending signal. SIGTERM asks for a poweroff and SIGINT for a reboot;
/// SIGCHLD only wakes the loop, which reaps children after every round.
fn handle_signals(signal_fd: Fd, shutdown_request: &mut Option<Shutdown>) {
    if signal_fd < 0 {
        return;
    }
    loop {
        let info = match signal::read_siginfo(signal_fd) {
            Ok(info) => info,
            Err(Errno::EINTR) => continue,
            Err(Errno::EAGAIN) => return,
            Err(error) => {
                slog!("slopinit: signalfd read failed: errno ", error.raw(), "\n");
                return;
            }
        };
        match i32::try_from(info.ssi_signo) {
            Ok(SIGTERM) => {
                slog!("slopinit: SIGTERM: poweroff\n");
                *shutdown_request = Some(Shutdown::PowerOff);
            }
            Ok(SIGINT) => {
                slog!("slopinit: SIGINT: reboot\n");
                *shutdown_request = Some(Shutdown::Reboot);
            }
            Ok(SIGHUP) => slog!("slopinit: SIGHUP ignored (reload is not implemented)\n"),
            _ => {}
        }
    }
}

/// Stops every unit, unmounts what PID 1 mounted, syncs and reboots or powers off.
/// If reboot(2) fails, PID 1 idles forever.
fn shutdown(table: &mut ServiceTable, init: &mut Init, request: Shutdown) -> ! {
    const MOUNT_POINTS: [&[u8]; 5] = [b"/run", b"/dev", b"/sys", b"/proc", b"/tmp"];
    let reboot = request == Shutdown::Reboot;

    init.shutting_down = true;
    slog!("slopinit: ", if reboot { "reboot" } else { "poweroff" }, ": stopping services\n");
    supervise::stop_all(table, init.order.get(..init.order_count).unwrap_or(&[]));
    init.control.close();
    for target in MOUNT_POINTS {
        match fs::umount2(target, 0) {
            Ok(()) | Err(Errno::EINVAL) | Err(Errno::ENOENT) => {}
            Err(error) => slog!("slopinit: umount ", target, " failed: errno ", error.raw(), "\n"),
        }
    }
    fs::sync();
    slog!("slopinit: ", if reboot { "rebooting" } else { "powering off" }, "\n");
    if let Err(error) = sys::reboot(if reboot { REBOOT_RESTART } else { REBOOT_POWER_OFF }) {
        slog!("slopinit: reboot(2) failed: errno ", error.raw(), "\n");
    }
    loop {
        sleep_seconds(1);
    }
}
