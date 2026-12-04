//! Process control: `fork`, `execve`, `waitpid`, sessions and process groups,
//! process identity (D-019) and process times. Thin wrappers over the x86_64 system
//! calls.

use crate::arch::{
    syscall0, syscall1, syscall2, syscall3, syscall4, SYS_EXECVE, SYS_FORK, SYS_GETGID,
    SYS_GETPGRP, SYS_GETPID, SYS_GETUID, SYS_KILL, SYS_SETPGID, SYS_SETSID, SYS_TIMES,
    SYS_WAIT4,
};
use crate::cstr::{with_path, CStringArray};
use crate::errno::{check, Errno, Result};

pub use crate::rt::{_exit, abort, atexit, exit};

/// A process or process-group ID.
pub type Pid = i32;

// waitpid(2) options.
pub const WNOHANG: i32 = 1;
pub const WUNTRACED: i32 = 2;
pub const WCONTINUED: i32 = 8;

/// A wait status as the kernel reports it (wait(2)).
#[derive(Copy, Clone, PartialEq, Eq, Debug)]
pub struct WaitStatus(pub i32);

impl WaitStatus {
    /// The process called `exit` or returned from `main`.
    pub fn exited(self) -> bool {
        self.0 & 0x7f == 0
    }
    /// The exit status; meaningful when [`WaitStatus::exited`] is true.
    pub fn exit_status(self) -> i32 {
        (self.0 & 0xff00) >> 8
    }
    /// The process was killed by a signal.
    pub fn signaled(self) -> bool {
        self.0 & 0x7f != 0 && self.0 & 0x7f != 0x7f
    }
    /// The signal that killed the process; meaningful when
    /// [`WaitStatus::signaled`] is true.
    pub fn term_signal(self) -> i32 {
        self.0 & 0x7f
    }
    pub fn core_dumped(self) -> bool {
        self.0 & 0x80 != 0
    }
    /// The process is stopped (reported with `WUNTRACED`).
    pub fn stopped(self) -> bool {
        self.0 & 0xff == 0x7f
    }
    /// The signal that stopped the process; meaningful when
    /// [`WaitStatus::stopped`] is true.
    pub fn stop_signal(self) -> i32 {
        (self.0 & 0xff00) >> 8
    }
    /// The process was resumed by SIGCONT (reported with `WCONTINUED`).
    pub fn continued(self) -> bool {
        self.0 == 0xffff
    }
}

/// Creates a child process. Returns 0 in the child and the child's PID in the
/// parent.
pub fn fork() -> Result<Pid> {
    // SAFETY: fork takes no arguments; the child is a single-threaded copy.
    check(unsafe { syscall0(SYS_FORK) }).map(|pid| pid as Pid)
}

/// Replaces the process image. `path` is not searched for in `PATH`; `argv` and
/// `envp` are NULL-terminated arrays of NUL-terminated strings. Returns only on
/// failure, with the error.
///
/// # Safety
///
/// `argv` and `envp` must each be null or a valid NULL-terminated array of pointers
/// to NUL-terminated strings.
pub unsafe fn execve_raw(path: &[u8], argv: *const *const u8, envp: *const *const u8) -> Errno {
    let result = with_path(path, |p| {
        // SAFETY: `p` is a valid path; the caller vouches for argv and envp.
        check(unsafe { syscall3(SYS_EXECVE, p as usize, argv as usize, envp as usize) })
    });
    match result {
        Err(error) => error,
        // execve does not return on success.
        Ok(_) => Errno::EINVAL,
    }
}

/// Replaces the process image, passing the current environment. Returns only on
/// failure, with the error.
pub fn execv(path: &[u8], argv: &CStringArray) -> Errno {
    // SAFETY: both arrays are valid for the duration of the call.
    unsafe { execve_raw(path, argv.as_ptr(), crate::env::environ()) }
}

/// Replaces the process image with an explicit environment. Returns only on
/// failure, with the error.
pub fn execve(path: &[u8], argv: &CStringArray, envp: &CStringArray) -> Errno {
    // SAFETY: both arrays are valid for the duration of the call.
    unsafe { execve_raw(path, argv.as_ptr(), envp.as_ptr()) }
}

/// Waits for a child. `pid` is -1 for any child, > 0 for one PID, 0 for the caller's
/// process group or < -1 for a group. Returns the PID and its status; with `WNOHANG`
/// the PID is 0 when no child is ready. Fails with `ECHILD` when there are no
/// children.
pub fn waitpid(pid: Pid, options: i32) -> Result<(Pid, WaitStatus)> {
    let mut status: i32 = 0;
    // SAFETY: the kernel writes one int into `status`; rusage is null.
    let ret = check(unsafe {
        syscall4(SYS_WAIT4, pid as usize, &mut status as *mut i32 as usize, options as usize, 0)
    })?;
    Ok((ret as Pid, WaitStatus(status)))
}

/// Creates a new session with the caller as its leader. Returns the session ID.
pub fn setsid() -> Result<Pid> {
    // SAFETY: setsid takes no arguments.
    check(unsafe { syscall0(SYS_SETSID) }).map(|sid| sid as Pid)
}

/// Moves process `pid` (0: the caller) into process group `pgid` (0: its own PID).
pub fn setpgid(pid: Pid, pgid: Pid) -> Result<()> {
    // SAFETY: setpgid takes two integers.
    check(unsafe { syscall2(SYS_SETPGID, pid as usize, pgid as usize) }).map(|_| ())
}

/// The caller's process group. Cannot fail.
pub fn getpgrp() -> Pid {
    // SAFETY: getpgrp takes no arguments.
    (unsafe { syscall0(SYS_GETPGRP) }) as Pid
}

/// The caller's process ID. Cannot fail.
pub fn getpid() -> Pid {
    // SAFETY: getpid takes no arguments.
    (unsafe { syscall0(SYS_GETPID) }) as Pid
}

/// The caller's real user ID. Cannot fail.
pub fn getuid() -> u32 {
    // SAFETY: getuid takes no arguments.
    (unsafe { syscall0(SYS_GETUID) }) as u32
}

/// The caller's real group ID. Cannot fail.
pub fn getgid() -> u32 {
    // SAFETY: getgid takes no arguments.
    (unsafe { syscall0(SYS_GETGID) }) as u32
}

/// Sends signal `sig` to a process (`pid > 0`), the caller's group (`0`), every
/// process it may signal (`-1`) or a process group (`pid < -1`). Signal 0 only
/// checks that the target exists.
pub fn kill(pid: Pid, sig: i32) -> Result<()> {
    // SAFETY: kill takes two integers.
    check(unsafe { syscall2(SYS_KILL, pid as usize, sig as usize) }).map(|_| ())
}

/// Process times in clock ticks (times(2)): the kernel's `struct tms` on x86_64.
#[repr(C)]
#[derive(Copy, Clone, PartialEq, Eq, Debug, Default)]
pub struct Tms {
    /// User CPU time of the caller.
    pub tms_utime: i64,
    /// System CPU time of the caller.
    pub tms_stime: i64,
    /// User CPU time of the children that were waited for.
    pub tms_cutime: i64,
    /// System CPU time of the children that were waited for.
    pub tms_cstime: i64,
}

const _: () = assert!(core::mem::size_of::<Tms>() == 32);

/// Clock ticks per second in [`Tms`] and in the value [`times`] returns: Linux
/// x86_64 counts 100 (USER_HZ, part of the kernel ABI).
pub const CLOCK_TICKS: i64 = 100;

/// The CPU times of the caller and of its waited-for children, with the number of
/// ticks since an arbitrary point in the past.
///
/// The tick count is not expected near the top of the unsigned range, where the
/// kernel's value would look like an error code.
pub fn times() -> Result<(i64, Tms)> {
    let mut tms = Tms::default();
    // SAFETY: the kernel writes one 32-byte struct tms.
    let ticks = check(unsafe { syscall1(SYS_TIMES, &mut tms as *mut Tms as usize) })?;
    Ok((ticks as i64, tms))
}
