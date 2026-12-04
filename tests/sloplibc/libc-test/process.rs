//! Process control tests (D-019): fork, pipes, waitpid, execve, kill, dup2, setsid,
//! process groups, process times and the terminal functions (D-030).

use sloplibc::arch::{syscall3, SYS_IOCTL};
use sloplibc::cstr::CStringArray;
use sloplibc::fd::{self, Fd, O_CLOEXEC, O_RDWR};
use sloplibc::process::{self, Pid, WaitStatus, WNOHANG};
use sloplibc::signal::{self, Disposition, SigSet};
use sloplibc::termios::{self, TCSADRAIN, TCSAFLUSH, TCSANOW};
use sloplibc::time::{self, Timespec};
use sloplibc::Errno;

use crate::harness::{self, expect, fail_fmt, is_err};

/// Waits for `pid` and returns its status, or `None` if the wait failed or reaped
/// something else.
fn reap(pid: Pid) -> Option<WaitStatus> {
    match process::waitpid(pid, 0) {
        Ok((reaped, status)) if reaped == pid => Some(status),
        _ => None,
    }
}

fn exited_with(status: Option<WaitStatus>, code: i32) -> bool {
    status.is_some_and(|status| status.exited() && status.exit_status() == code)
}

fn test_wait_status() {
    let exited = WaitStatus(37 << 8);
    let killed = WaitStatus(signal::SIGTERM);
    let dumped = WaitStatus(signal::SIGSEGV | 0x80);
    let stopped = WaitStatus((signal::SIGTSTP << 8) | 0x7f);
    let continued = WaitStatus(0xffff);

    expect(
        exited.exited() && exited.exit_status() == 37 && !exited.signaled() && !exited.stopped(),
        "WaitStatus decodes a normal exit",
    );
    expect(
        killed.signaled() && killed.term_signal() == signal::SIGTERM && !killed.exited() && !killed.core_dumped(),
        "WaitStatus decodes a death by signal",
    );
    expect(
        dumped.signaled() && dumped.term_signal() == signal::SIGSEGV && dumped.core_dumped(),
        "WaitStatus decodes a core dump",
    );
    expect(
        stopped.stopped() && stopped.stop_signal() == signal::SIGTSTP && !stopped.exited() && !stopped.signaled(),
        "WaitStatus decodes a stopped process",
    );
    expect(
        continued.continued() && !continued.exited() && !continued.signaled() && !exited.continued(),
        "WaitStatus decodes a continued process",
    );
}

fn test_fork_wait() {
    let mut byte = [0u8; 1];

    let Ok([reader, writer]) = fd::pipe2(0) else {
        expect(false, "pipe2 creates a pipe");
        return;
    };

    let pid = process::fork();
    expect(pid.is_ok(), "fork returns a pid");
    match pid {
        Ok(0) => {
            let _ = fd::close(reader);
            let _ = fd::write(writer, b"x");
            process::_exit(37)
        }
        Ok(pid) => {
            expect(pid > 0 && pid != process::getpid(), "fork returns the child's pid to the parent");
            let _ = fd::close(writer);
            expect(fd::read(reader, &mut byte) == Ok(1), "the child wrote through the pipe");
            expect(byte[0] == b'x', "the pipe carried the child's byte");
            expect(fd::read(reader, &mut byte) == Ok(0), "the pipe ends when the child exits");
            let _ = fd::close(reader);

            let status = reap(pid);
            expect(status.is_some(), "waitpid reaps the child");
            expect(status.is_some_and(WaitStatus::exited), "the child exited normally");
            expect(exited_with(status, 37), "waitpid reports the child's exit status");
        }
        Err(_) => {
            let _ = fd::close(reader);
            let _ = fd::close(writer);
        }
    }
}

fn test_wait_nohang_and_kill() {
    let pid = process::fork();
    expect(pid.is_ok(), "fork for the kill test");
    let pid = match pid {
        Ok(0) => {
            let _ = time::nanosleep(&Timespec { tv_sec: 10, tv_nsec: 0 });
            process::_exit(0)
        }
        Ok(pid) => pid,
        Err(_) => return,
    };

    expect(
        matches!(process::waitpid(pid, WNOHANG), Ok((0, _))),
        "waitpid WNOHANG reports a running child",
    );
    expect(process::kill(pid, signal::SIGTERM).is_ok(), "kill sends SIGTERM to the child");
    let status = reap(pid);
    expect(status.is_some(), "waitpid reaps the killed child");
    expect(status.is_some_and(WaitStatus::signaled), "the killed child was signalled");
    expect(
        status.is_some_and(|status| status.term_signal() == signal::SIGTERM),
        "waitpid reports SIGTERM",
    );

    // No children are left.
    expect(
        is_err(process::waitpid(-1, WNOHANG), Errno::ECHILD),
        "waitpid with no children fails with ECHILD",
    );
    expect(
        is_err(process::waitpid(pid, 0), Errno::ECHILD),
        "waitpid of a reaped child fails with ECHILD",
    );
}

fn test_argument_arrays() {
    let mut array = CStringArray::new();
    expect(array.is_empty() && array.get(0).is_none(), "a new CStringArray is empty");
    // SAFETY: the pointer array always ends with a NULL entry.
    expect(unsafe { (*array.as_ptr()).is_null() }, "an empty CStringArray is just the terminator");
    expect(array.push(b"first").is_ok() && array.push(b"").is_ok(), "push two strings");
    expect(
        is_err(array.push(b"bad\0string"), Errno::EINVAL),
        "push of a string with a NUL byte fails with EINVAL",
    );
    expect(array.len() == 2 && !array.is_empty(), "a rejected string is not added");
    expect(
        array.get(0) == Some(b"first") && array.get(1) == Some(b"") && array.get(2).is_none(),
        "get returns the strings without their terminators",
    );
    // SAFETY: the array holds two NUL-terminated strings followed by a NULL entry.
    unsafe {
        let raw = array.as_ptr();
        expect(
            sloplibc::cstr::bytes_from_ptr(*raw) == b"first"
                && sloplibc::cstr::bytes_from_ptr(*raw.add(1)) == b""
                && (*raw.add(2)).is_null(),
            "the pointer array is what execve expects",
        );
    }

    // Enough strings to move the pointer array several times.
    let mut ok = true;
    for _ in 0..500 {
        ok &= array.push(b"filler").is_ok();
    }
    // SAFETY: as above, with 502 entries.
    unsafe {
        let raw = array.as_ptr();
        ok &= (0..502).all(|i| !(*raw.add(i)).is_null()) && (*raw.add(502)).is_null();
        ok &= sloplibc::cstr::bytes_from_ptr(*raw) == b"first"
            && sloplibc::cstr::bytes_from_ptr(*raw.add(501)) == b"filler";
    }
    expect(ok && array.len() == 502, "a growing CStringArray keeps every string");

    expect(
        CStringArray::from_slices(&[b"a", b"b\0"]).is_err_and(|error| error == Errno::EINVAL),
        "from_slices rejects a string with a NUL byte",
    );
    expect(
        CStringArray::from_slices(&[b"a", b"bc"]).is_ok_and(|a| a.len() == 2 && a.get(1) == Some(b"bc")),
        "from_slices copies every string",
    );
}

fn test_exec_failure() {
    let program: &[u8] = b"/slop-no-such-program";
    let (Ok(argv), Ok(envp)) = (CStringArray::from_slices(&[program]), CStringArray::from_slices(&[])) else {
        expect(false, "build the argument vector for the failing execve");
        return;
    };

    expect(
        process::execve(program, &argv, &envp) == Errno::ENOENT,
        "execve of a missing file fails with ENOENT",
    );
    expect(
        process::execv(program, &argv) == Errno::ENOENT,
        "execv of a missing file fails with ENOENT",
    );
    expect(
        process::execv(b".", &argv) == Errno::EACCES,
        "execv of a directory fails with EACCES",
    );
    expect(
        process::execv(b"bad\0path", &argv) == Errno::EINVAL,
        "execv of a path with a NUL byte fails with EINVAL",
    );
}

/// `execv` passes the current environment on: a child changes a variable, runs this
/// program again in a mode that reports it, and the parent reads the report.
fn test_exec_environment() {
    let program: &[u8] = if harness::is_init() { b"/init" } else { b"/proc/self/exe" };
    let Ok(argv) = CStringArray::from_slices(&[program, b"slop-env-report"]) else {
        expect(false, "build the argument vector for the environment report");
        return;
    };
    let Ok([reader, writer]) = fd::pipe() else {
        expect(false, "pipe for the environment report");
        return;
    };

    match process::fork() {
        Ok(0) => {
            // The report goes to descriptor 1, which becomes the pipe; the pipe's
            // own descriptors are not close-on-exec, so close them by hand.
            let ready = sloplibc::env::set(b"SLOP_EXEC_VALUE", b"through execv", true).is_ok()
                && fd::dup2(writer, fd::STDOUT) == Ok(fd::STDOUT)
                && fd::close(reader).is_ok()
                && fd::close(writer).is_ok();
            if ready {
                let _ = process::execv(program, &argv);
            }
            process::_exit(100)
        }
        Ok(pid) => {
            let mut report = [0u8; 64];
            let mut len = 0;
            let _ = fd::close(writer);
            while let Ok(n) = fd::read(reader, &mut report[len..]) {
                if n == 0 {
                    break;
                }
                len += n;
            }
            let _ = fd::close(reader);
            expect(exited_with(reap(pid), 0), "the exec'd child exited successfully");
            expect(
                &report[..len] == b"value=through execv\n",
                "execv passes the changed environment to the new program",
            );
        }
        Err(_) => {
            expect(false, "fork for the environment report");
            let _ = fd::close(reader);
            let _ = fd::close(writer);
        }
    }
}

/// The mode [`test_exec_environment`] runs in a child: prints one variable.
pub fn report_environment() -> i32 {
    match sloplibc::env::get(b"SLOP_EXEC_VALUE") {
        Some(value) => {
            sloplibc::println!("value={}", sloplibc::bytes::Lossy(&value));
            0
        }
        None => 1,
    }
}

fn test_dup2_and_setsid() {
    let Ok([reader, writer]) = fd::pipe() else {
        expect(false, "pipe creates a pipe");
        return;
    };

    let pid = process::fork();
    expect(pid.is_ok(), "fork for dup2/setsid");
    let pid = match pid {
        Ok(0) => {
            let session = process::setsid().unwrap_or(-1);
            let _ = fd::write(writer, &session.to_ne_bytes());
            if session > 0 && fd::dup2(writer, 10) == Ok(10) {
                let _ = fd::write(10, b"d");
                let _ = fd::close(10);
            }
            process::_exit(0)
        }
        Ok(pid) => pid,
        Err(_) => {
            let _ = fd::close(reader);
            let _ = fd::close(writer);
            return;
        }
    };

    let mut session = [0u8; 4];
    let mut byte = [0u8; 1];
    let _ = fd::close(writer);
    expect(fd::read(reader, &mut session) == Ok(4), "the child reported its setsid result");
    expect(Pid::from_ne_bytes(session) == pid, "setsid returns the new session id");
    expect(fd::read(reader, &mut byte) == Ok(1), "dup2 gave the child a second descriptor");
    expect(byte[0] == b'd', "the byte written through the copy is correct");
    let _ = fd::close(reader);

    expect(exited_with(reap(pid), 0), "the dup2 child exited successfully");

    expect(is_err(fd::dup2(-1, 1), Errno::EBADF), "dup2 with a bad source fails with EBADF");
    // A process group leader cannot start a session; the host runs this program as
    // one only sometimes, so the check uses a child that makes itself a leader.
    match process::fork() {
        Ok(0) => {
            let refused = process::setpgid(0, 0).is_ok() && is_err(process::setsid(), Errno::EPERM);
            process::_exit(if refused { 0 } else { 1 })
        }
        Ok(pid) => expect(exited_with(reap(pid), 0), "setsid of a group leader fails with EPERM"),
        Err(_) => expect(false, "fork for the setsid refusal"),
    }
}

/// Steps 6-17 on the controlling terminal `tty`; 0, or the failed step's number.
fn terminal_steps(tty: Fd) -> i32 {
    let Ok(original) = termios::tcgetattr(tty) else {
        return 6;
    };
    let mut changed = original;
    changed.c_lflag ^= termios::ECHO;
    if termios::tcsetattr(tty, TCSANOW, &changed).is_err()
        || !termios::tcgetattr(tty).is_ok_and(|check| check.c_lflag == changed.c_lflag)
    {
        return 7;
    }
    if termios::tcsetattr(tty, TCSADRAIN, &original).is_err()
        || termios::tcsetattr(tty, TCSAFLUSH, &original).is_err()
        || termios::tcgetattr(tty) != Ok(original)
    {
        return 8;
    }
    if !is_err(termios::tcsetattr(tty, 3, &original), Errno::EINVAL)
        || !is_err(termios::tcsetattr(tty, -1, &original), Errno::EINVAL)
    {
        return 9;
    }

    // The noncanonical, no-echo mode of the shell's line editor: every flag and
    // control character it changes is stored and read back, and the original
    // attributes come back unchanged.
    let mut raw = original;
    raw.c_iflag &= !termios::IXON;
    raw.c_lflag &= !(termios::ICANON | termios::ECHO | termios::ECHONL | termios::IEXTEN);
    raw.c_cc[termios::VMIN] = 1;
    raw.c_cc[termios::VTIME] = 0;
    let editor_mode = |check: &termios::Termios| {
        check.c_iflag & termios::IXON == 0
            && check.c_lflag & (termios::ICANON | termios::ECHO | termios::ECHONL | termios::IEXTEN) == 0
            && check.c_lflag & termios::ISIG == original.c_lflag & termios::ISIG
            && check.c_cc[termios::VMIN] == 1
            && check.c_cc[termios::VTIME] == 0
    };
    // A new pseudo-terminal starts in canonical mode with echo, start/stop control
    // and extended input processing on.
    let default_mode = termios::ICANON | termios::ECHO | termios::IEXTEN;
    if original.c_lflag & default_mode != default_mode
        || original.c_iflag & termios::IXON == 0
        || termios::tcsetattr(tty, TCSANOW, &raw).is_err()
        || !termios::tcgetattr(tty).is_ok_and(|check| editor_mode(&check))
        || termios::tcsetattr(tty, TCSANOW, &original).is_err()
        || termios::tcgetattr(tty) != Ok(original)
    {
        return 16;
    }

    // The window size is stored by the terminal and read back unchanged.
    let size = termios::Winsize { ws_row: 24, ws_col: 132, ws_xpixel: 0, ws_ypixel: 0 };
    let wide = termios::Winsize { ws_row: 65535, ws_col: 65535, ws_xpixel: 1, ws_ypixel: 2 };
    if termios::tcgetwinsize(tty).is_err()
        || termios::tcsetwinsize(tty, &size).is_err()
        || termios::tcgetwinsize(tty) != Ok(size)
        || termios::tcsetwinsize(tty, &wide).is_err()
        || termios::tcgetwinsize(tty) != Ok(wide)
    {
        return 17;
    }

    // Hand the terminal to another process group and take it back. The other
    // process waits for end of file on the gate pipe, which closing its write end
    // here sends.
    let Ok([gate_read, gate_write]) = fd::pipe2(O_CLOEXEC) else {
        return 10;
    };
    let other = process::fork();
    if other == Ok(0) {
        let mut byte = [0u8; 1];
        let _ = process::setpgid(0, 0);
        let _ = fd::close(gate_write);
        let _ = fd::read(gate_read, &mut byte);
        process::_exit(0)
    }
    let _ = fd::close(gate_read);
    let me = process::getpid();
    let mut step = 0;
    match other {
        // The child may already have moved itself, which is not an error.
        Ok(other) if process::setpgid(other, other).is_ok_and_or_eacces() => {
            if termios::tcsetpgrp(tty, other).is_err() || termios::tcgetpgrp(tty) != Ok(other) {
                step = 12;
            } else {
                // Now in the background: SIGTTOU must be blocked to take the
                // terminal back.
                let mut ttou = SigSet::empty();
                let _ = ttou.add(signal::SIGTTOU);
                if signal::sigprocmask(signal::SIG_BLOCK, Some(&ttou)).is_err()
                    || termios::tcsetpgrp(tty, me).is_err()
                    || termios::tcgetpgrp(tty) != Ok(me)
                {
                    step = 13;
                }
            }
        }
        _ => step = 11,
    }
    let _ = fd::close(gate_write);
    if let Ok(other) = other {
        if reap(other).is_none() && step == 0 {
            step = 14;
        }
    }
    // Process group 1 belongs to another session.
    if step == 0 && !is_err(termios::tcsetpgrp(tty, 1), Errno::EPERM) {
        step = 15;
    }
    step
}

/// `setpgid` on a child races with the child's own `setpgid(0, 0)`; once the child
/// has a group of its own the parent's call is answered with `EACCES` only if the
/// child has also called `execve`, so both outcomes below mean "the child is in its
/// group".
trait GroupResult {
    fn is_ok_and_or_eacces(&self) -> bool;
}

impl GroupResult for sloplibc::Result<()> {
    fn is_ok_and_or_eacces(&self) -> bool {
        matches!(self, Ok(()) | Err(Errno::EACCES))
    }
}

/// Appends `number` in decimal to `path[len..]` and returns the new length.
fn append_decimal(path: &mut [u8], mut len: usize, number: u32) -> usize {
    let mut digits = [0u8; 10];
    let mut count = 0;
    let mut rest = number;

    loop {
        digits[count] = b'0' + (rest % 10) as u8;
        count += 1;
        rest /= 10;
        if rest == 0 {
            break;
        }
    }
    while count > 0 {
        count -= 1;
        path[len] = digits[count];
        len += 1;
    }
    len
}

/// Runs in a forked child that becomes a session leader with a pseudo-terminal as
/// its controlling terminal. Returns 0, or the number of the first failed step.
fn terminal_child() -> i32 {
    // TIOCSPTLCK and TIOCGPTN (ioctl_tty(2)): unlock the secondary, read its number.
    const TIOCSPTLCK: usize = 0x4004_5431;
    const TIOCGPTN: usize = 0x8004_5430;
    let zero: i32 = 0;
    let mut number: u32 = 0;

    // Closing the primary side at the end hangs up this session's terminal.
    if process::setsid() != Ok(process::getpid())
        || signal::sigaction(signal::SIGHUP, Some(Disposition::Ignore)).is_err()
    {
        return 1;
    }
    let Ok(primary) = fd::open(b"/dev/ptmx", O_RDWR | O_CLOEXEC, 0) else {
        return 2;
    };
    // SAFETY: both requests take a pointer to one int, which lives on this frame.
    let unlocked = unsafe {
        syscall3(SYS_IOCTL, primary as usize, TIOCSPTLCK, &raw const zero as usize) == 0
            && syscall3(SYS_IOCTL, primary as usize, TIOCGPTN, &raw mut number as usize) == 0
    };
    if !unlocked {
        let _ = fd::close(primary);
        return 3;
    }
    let mut path = [0u8; 32];
    path[..9].copy_from_slice(b"/dev/pts/");
    let len = append_decimal(&mut path, 9, number);

    // No O_NOCTTY: the terminal becomes this session's controlling terminal.
    let tty = fd::open(&path[..len], O_RDWR | O_CLOEXEC, 0);
    let me = process::getpid();
    let step = match tty {
        Err(_) => 4,
        Ok(tty) if process::getpgrp() != me || termios::tcgetpgrp(tty) != Ok(me) => 5,
        Ok(tty) if !termios::isatty(tty) || termios::isatty(primary + 1000) => 5,
        Ok(tty) => terminal_steps(tty),
    };
    if let Ok(tty) = tty {
        let _ = fd::close(tty);
    }
    let _ = fd::close(primary);
    step
}

fn test_terminal() {
    let Ok([reader, writer]) = fd::pipe2(O_CLOEXEC) else {
        expect(false, "terminal: pipe2");
        return;
    };
    expect(
        termios::tcgetattr(reader).is_err_and(|error| error == Errno::ENOTTY),
        "tcgetattr of a pipe fails with ENOTTY",
    );
    expect(!termios::isatty(reader), "a pipe is not a terminal");
    expect(
        is_err(termios::tcgetpgrp(reader), Errno::ENOTTY),
        "tcgetpgrp of a pipe fails with ENOTTY",
    );
    expect(
        is_err(termios::tcsetpgrp(reader, process::getpgrp()), Errno::ENOTTY),
        "tcsetpgrp of a pipe fails with ENOTTY",
    );
    expect(
        is_err(termios::tcgetwinsize(reader), Errno::ENOTTY),
        "tcgetwinsize of a pipe fails with ENOTTY",
    );
    expect(
        is_err(termios::tcsetwinsize(reader, &termios::Winsize::default()), Errno::ENOTTY),
        "tcsetwinsize of a pipe fails with ENOTTY",
    );
    expect(
        is_err(termios::tcgetwinsize(-1), Errno::EBADF),
        "tcgetwinsize of fd -1 fails with EBADF",
    );
    expect(
        termios::IXON == 0o2000
            && termios::ICANON == 0o2
            && termios::ECHO == 0o10
            && termios::ECHONL == 0o100
            && termios::IEXTEN == 0o100000
            && termios::VTIME == 5
            && termios::VMIN == 6,
        "terminal mode constants have their x86_64 Linux values",
    );
    let _ = fd::close(reader);
    let _ = fd::close(writer);

    let blank = termios::Termios {
        c_iflag: 0,
        c_oflag: 0,
        c_cflag: 0,
        c_lflag: 0,
        c_line: 0,
        c_cc: [0; termios::NCCS],
    };
    expect(
        is_err(termios::tcsetattr(-1, TCSANOW, &blank), Errno::EBADF),
        "tcsetattr of fd -1 fails with EBADF",
    );
    expect(
        termios::tcgetattr(-1).is_err_and(|error| error == Errno::EBADF),
        "tcgetattr of fd -1 fails with EBADF",
    );

    // PID 1 (QEMU) is in process group 0; a new group leader is in its own.
    expect(process::getpgrp() >= 0, "getpgrp returns a process group");
    match process::fork() {
        Ok(0) => {
            let leads = process::setpgid(0, 0).is_ok() && process::getpgrp() == process::getpid();
            process::_exit(if leads { 0 } else { 1 })
        }
        Ok(leader) => expect(
            exited_with(reap(leader), 0),
            "getpgrp names the group a child leads after setpgid(0, 0)",
        ),
        Err(_) => expect(false, "fork for the process group check"),
    }
    expect(
        is_err(process::setpgid(0, -1), Errno::EINVAL),
        "setpgid with a negative group fails with EINVAL",
    );

    // The QEMU test image (PID 1) has no devpts; pseudo-terminals are host-only.
    if process::getpid() == 1 {
        return;
    }
    match process::fork() {
        Ok(0) => process::_exit(terminal_child()),
        Ok(pid) => {
            let status = reap(pid);
            expect(status.is_some(), "terminal: reap the child");
            if !exited_with(status, 0) {
                fail_fmt(format_args!(
                    "tcgetattr/tcsetattr/tcgetwinsize/tcsetwinsize/tcgetpgrp/tcsetpgrp/getpgrp on a pseudo-terminal \
                     (wait status {:#x}; the exit code names the failed step)",
                    status.map_or(-1, |status| status.0)
                ));
            }
        }
        Err(_) => expect(false, "fork for the terminal test"),
    }
}

/// A child burns CPU until `times` counts two ticks of its own; once waited for,
/// they appear in the parent's children times.
fn test_times() {
    let before = process::times();
    expect(
        before.is_ok_and(|(_, tms)| tms.tms_utime >= 0 && tms.tms_stime >= 0),
        "times reports the caller's times",
    );
    let Ok((start, before)) = before else {
        return;
    };

    let pid = match process::fork() {
        Ok(0) => {
            for _ in 0..2_000_000_000u64 {
                match process::times() {
                    Ok((_, own)) if own.tms_utime + own.tms_stime >= 2 => process::_exit(0),
                    Ok(_) => {}
                    Err(_) => process::_exit(2),
                }
            }
            process::_exit(1)
        }
        Ok(pid) => pid,
        Err(_) => {
            expect(false, "fork for the times test");
            return;
        }
    };
    expect(exited_with(reap(pid), 0), "times counts a child's CPU time");

    let after = process::times();
    expect(after.is_ok(), "times after the child");
    if let Ok((end, after)) = after {
        expect(end >= start, "times' tick count does not go backwards");
        expect(
            after.tms_cutime + after.tms_cstime >= before.tms_cutime + before.tms_cstime + 2,
            "times adds a waited-for child's CPU time",
        );
        expect(
            after.tms_utime >= before.tms_utime && after.tms_stime >= before.tms_stime,
            "the caller's own times do not go backwards",
        );
    }
    expect(process::CLOCK_TICKS == 100, "times counts 100 ticks a second");
}

fn test_identity() {
    let pid = process::getpid();
    let Ok([reader, writer]) = fd::pipe() else {
        expect(false, "pipe for the identity check");
        return;
    };
    match process::fork() {
        Ok(0) => {
            let _ = fd::write(writer, &process::getpid().to_ne_bytes());
            process::_exit(0)
        }
        Ok(child) => {
            let mut reported = [0u8; 4];
            let _ = fd::close(writer);
            expect(
                fd::read(reader, &mut reported) == Ok(4) && Pid::from_ne_bytes(reported) == child,
                "getpid in a child is the pid fork returned",
            );
            expect(process::getpid() == pid, "getpid is unchanged in the parent");
            expect(exited_with(reap(child), 0), "reap the identity child");
        }
        Err(_) => {
            expect(false, "fork for the identity check");
            let _ = fd::close(writer);
        }
    }
    let _ = fd::close(reader);
    expect(process::kill(pid, 0).is_ok(), "kill with signal 0 finds the caller");
}

pub fn run() {
    test_wait_status();
    test_times();
    test_terminal();
    test_fork_wait();
    test_wait_nohang_and_kill();
    test_argument_arrays();
    test_exec_failure();
    test_exec_environment();
    test_dup2_and_setsid();
    test_identity();
}
