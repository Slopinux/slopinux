//! Signal sets, the signal mask, signalfd and dispositions (D-019, D-030). No
//! asynchronous handler is ever installed: signals are blocked, delivered as signalfd
//! records and decoded by the test.

use sloplibc::fd;
use sloplibc::poll::{self, PollFd, POLLIN};
use sloplibc::process::{self, WaitStatus};
use sloplibc::signal::{
    self, Disposition, SigSet, SFD_CLOEXEC, SFD_NONBLOCK, SIGKILL, SIGTERM, SIGUSR1, SIGUSR2,
    SIG_BLOCK, SIG_SETMASK, SIG_UNBLOCK,
};
use sloplibc::Errno;

use crate::harness::{expect, is_err};

fn reap(pid: process::Pid) -> Option<WaitStatus> {
    match process::waitpid(pid, 0) {
        Ok((reaped, status)) if reaped == pid => Some(status),
        _ => None,
    }
}

fn test_signal_sets() {
    let mut set = SigSet::empty();

    expect(set.0 == 0, "an empty set has no bits");
    expect(set.add(SIGUSR1).is_ok(), "add SIGUSR1");
    expect(set.contains(SIGUSR1) == Ok(true), "SIGUSR1 is in the set");
    expect(set.contains(SIGUSR2) == Ok(false), "SIGUSR2 is not in the set");
    expect(set.0 == 1 << (SIGUSR1 - 1), "signal n is bit n - 1, as in the kernel");
    expect(set.remove(SIGUSR1).is_ok(), "remove SIGUSR1");
    expect(set.contains(SIGUSR1) == Ok(false), "SIGUSR1 left the set");

    let all = SigSet::full();
    expect(all.contains(SIGTERM) == Ok(true), "the full set contains SIGTERM");
    expect(all.contains(SIGKILL) == Ok(true), "the full set contains SIGKILL");
    expect(
        all.contains(1) == Ok(true) && all.contains(signal::NSIG) == Ok(true),
        "the full set contains signals 1 and 64",
    );

    expect(is_err(set.add(0), Errno::EINVAL), "add of signal 0 fails with EINVAL");
    expect(is_err(set.add(65), Errno::EINVAL), "add of signal 65 fails with EINVAL");
    expect(is_err(set.add(-1), Errno::EINVAL), "add of signal -1 fails with EINVAL");
    expect(is_err(set.remove(0), Errno::EINVAL), "remove of signal 0 fails with EINVAL");
    expect(is_err(set.contains(65), Errno::EINVAL), "contains of signal 65 fails with EINVAL");
    expect(set.add(signal::NSIG).is_ok() && set.0 == 1 << 63, "signal 64 is the top bit");
    expect(set.0 == 1 << 63, "failed calls left the set alone");
}

fn test_signalfd() {
    let mut set = SigSet::empty();
    expect(set.add(SIGUSR1).is_ok(), "signalfd: add SIGUSR1");
    let old = signal::sigprocmask(SIG_BLOCK, Some(&set));
    expect(old.is_ok(), "signalfd: block SIGUSR1");
    let old = old.unwrap_or_default();
    expect(
        signal::sigprocmask(SIG_BLOCK, None).is_ok_and(|now| now.contains(SIGUSR1) == Ok(true)),
        "sigprocmask without a set reads the mask, which holds SIGUSR1",
    );

    let sfd = signal::signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    expect(sfd.is_ok(), "signalfd creates a descriptor");
    if let Ok(sfd) = sfd {
        expect(
            fd::fcntl(sfd, fd::F_GETFD, 0) == Ok(fd::FD_CLOEXEC),
            "SFD_CLOEXEC sets FD_CLOEXEC",
        );
        expect(
            is_err(signal::read_siginfo(sfd), Errno::EAGAIN),
            "an idle non-blocking signalfd read fails with EAGAIN",
        );

        expect(process::kill(process::getpid(), SIGUSR1).is_ok(), "kill queues SIGUSR1");
        let mut fds = [PollFd::new(sfd, POLLIN)];
        expect(poll::poll(&mut fds, 1000) == Ok(1), "poll sees the pending signal");
        expect(fds[0].revents & POLLIN != 0, "poll reports POLLIN");
        let info = signal::read_siginfo(sfd);
        expect(info.is_ok(), "signalfd read returns one record");
        if let Ok(info) = info {
            expect(info.ssi_signo == SIGUSR1 as u32, "signalfd reports SIGUSR1");
            expect(info.ssi_pid == process::getpid() as u32, "signalfd reports the sender pid");
            expect(info.ssi_uid == process::getuid(), "signalfd reports the sender uid");
        }
        expect(
            is_err(signal::read_siginfo(sfd), Errno::EAGAIN),
            "the record is consumed by the read",
        );

        // A signal outside the descriptor's mask is not delivered through it.
        let mut usr2 = SigSet::empty();
        let _ = usr2.add(SIGUSR2);
        expect(signal::sigprocmask(SIG_BLOCK, Some(&usr2)).is_ok(), "signalfd: block SIGUSR2");
        expect(process::kill(process::getpid(), SIGUSR2).is_ok(), "kill queues SIGUSR2");
        expect(
            is_err(signal::read_siginfo(sfd), Errno::EAGAIN),
            "a signal outside the mask is not read",
        );
        // Updating the descriptor's mask (fd != -1) makes the pending SIGUSR2 visible.
        let _ = set.add(SIGUSR2);
        expect(signal::signalfd(sfd, &set, 0) == Ok(sfd), "signalfd updates an existing descriptor");
        expect(
            signal::read_siginfo(sfd).is_ok_and(|info| info.ssi_signo == SIGUSR2 as u32),
            "the updated descriptor delivers SIGUSR2",
        );
        expect(fd::close(sfd).is_ok(), "signalfd descriptor closes");
    }

    expect(
        signal::sigprocmask(SIG_SETMASK, Some(&old)).is_ok_and(|was| was.contains(SIGUSR2) == Ok(true)),
        "signalfd: restore the old mask, returning the mask it replaced",
    );
    expect(
        signal::sigprocmask(SIG_UNBLOCK, None).is_ok_and(|now| now == old),
        "the old mask is back",
    );

    expect(
        is_err(signal::sigprocmask(99, Some(&set)), Errno::EINVAL),
        "sigprocmask with a bad how fails with EINVAL",
    );
    expect(
        is_err(signal::sigprocmask(-1, None), Errno::EINVAL),
        "sigprocmask with a negative how fails with EINVAL",
    );
    expect(is_err(signal::signalfd(-1, &set, -1), Errno::EINVAL), "signalfd with bad flags fails with EINVAL");
    expect(is_err(signal::read_siginfo(-1), Errno::EBADF), "read_siginfo of fd -1 fails with EBADF");

    expect(process::kill(process::getpid(), 0).is_ok(), "kill(pid, 0) probes the process");
    expect(
        is_err(process::kill(i32::MAX, 0), Errno::ESRCH),
        "kill of a missing pid fails with ESRCH",
    );
    expect(
        is_err(process::kill(process::getpid(), 65), Errno::EINVAL),
        "kill with signal 65 fails with EINVAL",
    );
}

/// Dispositions: SIG_IGN survives a real signal, SIG_DFL is restored, handlers are
/// refused.
fn test_sigaction() {
    expect(signal::sigaction(SIGUSR1, None) == Ok(Disposition::Default), "SIGUSR1 starts with SIG_DFL");
    expect(
        signal::sigaction(SIGUSR1, Some(Disposition::Ignore)) == Ok(Disposition::Default),
        "sigaction installs SIG_IGN and returns the previous SIG_DFL",
    );
    expect(process::kill(process::getpid(), SIGUSR1).is_ok(), "an ignored SIGUSR1 is sent");
    expect(
        signal::sigaction(SIGUSR1, None) == Ok(Disposition::Ignore),
        "the process survives an ignored SIGUSR1 and reads SIG_IGN back",
    );

    match process::fork() {
        // SIG_IGN is inherited by a child.
        Ok(0) => {
            let inherited = signal::sigaction(SIGUSR1, None) == Ok(Disposition::Ignore);
            process::_exit(if inherited { 0 } else { 1 })
        }
        Ok(pid) => expect(
            reap(pid).is_some_and(|s| s.exited() && s.exit_status() == 0),
            "a forked child inherits SIG_IGN",
        ),
        Err(_) => expect(false, "fork for the SIG_IGN inheritance check"),
    }

    expect(
        signal::sigaction(SIGUSR1, Some(Disposition::Default)) == Ok(Disposition::Ignore),
        "sigaction restores SIG_DFL and returns SIG_IGN",
    );
    match process::fork() {
        Ok(0) => {
            let _ = process::kill(process::getpid(), SIGUSR1);
            process::_exit(0)
        }
        Ok(pid) => expect(
            reap(pid).is_some_and(|s| s.signaled() && s.term_signal() == SIGUSR1),
            "SIG_DFL SIGUSR1 terminates a child",
        ),
        Err(_) => expect(false, "fork for the SIG_DFL check"),
    }

    expect(
        is_err(signal::sigaction(SIGUSR1, Some(Disposition::Handler(0x1000))), Errno::EINVAL),
        "sigaction refuses a function handler with EINVAL",
    );
    expect(
        signal::sigaction(SIGUSR1, None) == Ok(Disposition::Default),
        "a refused handler leaves the disposition alone",
    );
    expect(
        is_err(signal::sigaction(SIGKILL, Some(Disposition::Ignore)), Errno::EINVAL),
        "sigaction of SIGKILL fails with EINVAL",
    );
    expect(
        is_err(signal::sigaction(signal::SIGSTOP, Some(Disposition::Default)), Errno::EINVAL),
        "sigaction of SIGSTOP fails with EINVAL",
    );
    expect(is_err(signal::sigaction(0, None), Errno::EINVAL), "sigaction of signal 0 fails with EINVAL");
    expect(is_err(signal::sigaction(65, None), Errno::EINVAL), "sigaction of signal 65 fails with EINVAL");
    expect(
        signal::sigaction(SIGKILL, None) == Ok(Disposition::Default),
        "sigaction reads SIGKILL's disposition",
    );
}

pub fn run() {
    test_signal_sets();
    test_signalfd();
    test_sigaction();
}
