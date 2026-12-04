//! Signal masks, dispositions and `signalfd` (signal(7), signalfd(2); D-019, D-030).
//!
//! Slopinux blocks the signals it cares about and reads them from a file descriptor
//! instead of installing asynchronous handlers. [`sigaction`] can therefore only set
//! the dispositions "default" and "ignore"; there is no way to install a handler.

use core::mem::{offset_of, size_of, MaybeUninit};

use crate::arch::{syscall4, SYS_RT_SIGACTION, SYS_RT_SIGPROCMASK, SYS_SIGNALFD4};
use crate::errno::{check, Errno, Result};
use crate::fd::Fd;

pub use crate::process::kill;

// x86_64 Linux signal numbers (signal(7), D-006).
pub const SIGHUP: i32 = 1;
pub const SIGINT: i32 = 2;
pub const SIGQUIT: i32 = 3;
pub const SIGILL: i32 = 4;
pub const SIGTRAP: i32 = 5;
pub const SIGABRT: i32 = 6;
pub const SIGBUS: i32 = 7;
pub const SIGFPE: i32 = 8;
pub const SIGKILL: i32 = 9;
pub const SIGUSR1: i32 = 10;
pub const SIGSEGV: i32 = 11;
pub const SIGUSR2: i32 = 12;
pub const SIGPIPE: i32 = 13;
pub const SIGALRM: i32 = 14;
pub const SIGTERM: i32 = 15;
pub const SIGSTKFLT: i32 = 16;
pub const SIGCHLD: i32 = 17;
pub const SIGCONT: i32 = 18;
pub const SIGSTOP: i32 = 19;
pub const SIGTSTP: i32 = 20;
pub const SIGTTIN: i32 = 21;
pub const SIGTTOU: i32 = 22;
pub const SIGURG: i32 = 23;
pub const SIGXCPU: i32 = 24;
pub const SIGXFSZ: i32 = 25;
pub const SIGVTALRM: i32 = 26;
pub const SIGPROF: i32 = 27;
pub const SIGWINCH: i32 = 28;
pub const SIGIO: i32 = 29;
pub const SIGPWR: i32 = 30;
pub const SIGSYS: i32 = 31;

/// Highest signal number the kernel accepts.
pub const NSIG: i32 = 64;

// sigprocmask(2) operations.
pub const SIG_BLOCK: i32 = 0;
pub const SIG_UNBLOCK: i32 = 1;
pub const SIG_SETMASK: i32 = 2;

// signalfd(2) flags.
pub const SFD_CLOEXEC: i32 = 0o2000000;
pub const SFD_NONBLOCK: i32 = 0o4000;

/// The kernel's sigset size in bytes on x86_64.
const SIGSET_SIZE: usize = 8;

fn valid_signal(signum: i32) -> bool {
    (1..=NSIG).contains(&signum)
}

/// A set of signals: bit `n - 1` stands for signal `n`, as in the kernel.
#[repr(transparent)]
#[derive(Copy, Clone, PartialEq, Eq, Debug, Default)]
pub struct SigSet(pub u64);

impl SigSet {
    /// The empty set.
    pub const fn empty() -> SigSet {
        SigSet(0)
    }

    /// The set of every signal.
    pub const fn full() -> SigSet {
        SigSet(!0)
    }

    /// Adds `signum`. Fails with `EINVAL` for a number outside `1..=64`.
    pub fn add(&mut self, signum: i32) -> Result<()> {
        if !valid_signal(signum) {
            return Err(Errno::EINVAL);
        }
        self.0 |= 1 << (signum - 1);
        Ok(())
    }

    /// Removes `signum`. Fails with `EINVAL` for a number outside `1..=64`.
    pub fn remove(&mut self, signum: i32) -> Result<()> {
        if !valid_signal(signum) {
            return Err(Errno::EINVAL);
        }
        self.0 &= !(1 << (signum - 1));
        Ok(())
    }

    /// Whether `signum` is in the set. Fails with `EINVAL` for a number outside
    /// `1..=64`.
    pub fn contains(&self, signum: i32) -> Result<bool> {
        if !valid_signal(signum) {
            return Err(Errno::EINVAL);
        }
        Ok(self.0 & (1 << (signum - 1)) != 0)
    }
}

/// Changes the signal mask (`how` is `SIG_BLOCK`, `SIG_UNBLOCK` or `SIG_SETMASK`)
/// and returns the previous mask. With `set` `None` the mask is only read.
pub fn sigprocmask(how: i32, set: Option<&SigSet>) -> Result<SigSet> {
    if !(SIG_BLOCK..=SIG_SETMASK).contains(&how) {
        return Err(Errno::EINVAL);
    }
    let mut old = SigSet::empty();
    let set_ptr = set.map_or(core::ptr::null(), |s| s as *const SigSet);
    // SAFETY: `set_ptr` is null or a valid 8-byte set; the kernel writes 8 bytes
    // into `old`.
    check(unsafe {
        syscall4(
            SYS_RT_SIGPROCMASK,
            how as usize,
            set_ptr as usize,
            &mut old as *mut SigSet as usize,
            SIGSET_SIZE,
        )
    })?;
    Ok(old)
}

/// Creates (`fd == -1`) or updates a signalfd for `mask`. The signals must be
/// blocked with [`sigprocmask`] first, or their default action runs instead.
pub fn signalfd(fd: Fd, mask: &SigSet, flags: i32) -> Result<Fd> {
    // SAFETY: `mask` is a valid 8-byte set.
    check(unsafe {
        syscall4(SYS_SIGNALFD4, fd as usize, mask as *const SigSet as usize, SIGSET_SIZE, flags as usize)
    })
    .map(|fd| fd as Fd)
}

/// The record a signalfd delivers: the x86_64 Linux `struct signalfd_siginfo`, 128
/// bytes.
#[repr(C)]
#[derive(Copy, Clone, Debug)]
pub struct SignalfdSiginfo {
    pub ssi_signo: u32,
    pub ssi_errno: i32,
    pub ssi_code: i32,
    pub ssi_pid: u32,
    pub ssi_uid: u32,
    pub ssi_fd: i32,
    pub ssi_tid: u32,
    pub ssi_band: u32,
    pub ssi_overrun: u32,
    pub ssi_trapno: u32,
    pub ssi_status: i32,
    pub ssi_int: i32,
    pub ssi_ptr: u64,
    pub ssi_utime: u64,
    pub ssi_stime: u64,
    pub ssi_addr: u64,
    pub ssi_addr_lsb: u16,
    pad2: u16,
    pub ssi_syscall: i32,
    pub ssi_call_addr: u64,
    pub ssi_arch: u32,
    pad: [u8; 28],
}

// The kernel writes this structure directly; catch layout drift.
const _: () = assert!(size_of::<SignalfdSiginfo>() == 128);
const _: () = assert!(offset_of!(SignalfdSiginfo, ssi_status) == 40);
const _: () = assert!(offset_of!(SignalfdSiginfo, ssi_ptr) == 48);

/// Reads one record from a signalfd. A non-blocking descriptor with no pending
/// signal fails with `EAGAIN`; a short read fails with `EIO`.
pub fn read_siginfo(fd: Fd) -> Result<SignalfdSiginfo> {
    let mut info = MaybeUninit::<SignalfdSiginfo>::zeroed();
    // SAFETY: the buffer is 128 writable bytes.
    let buf = unsafe {
        core::slice::from_raw_parts_mut(info.as_mut_ptr().cast::<u8>(), size_of::<SignalfdSiginfo>())
    };
    let got = crate::fd::read(fd, buf)?;
    if got != size_of::<SignalfdSiginfo>() {
        return Err(Errno::EIO);
    }
    // SAFETY: zero-initialised and then filled by the kernel; every bit pattern is a
    // valid SignalfdSiginfo.
    Ok(unsafe { info.assume_init() })
}

/// What happens when a signal is delivered.
#[derive(Copy, Clone, PartialEq, Eq, Debug)]
pub enum Disposition {
    /// The signal's default action.
    Default,
    /// The signal is discarded.
    Ignore,
    /// A handler function at this address. Slopinux never installs one; this can
    /// only be inherited from a foreign program that started the process.
    Handler(usize),
}

/// Kernel ABI for rt_sigaction(2) on x86_64 (D-006).
#[repr(C)]
struct KernelSigaction {
    handler: usize,
    flags: usize,
    restorer: usize,
    mask: u64,
}

const KERNEL_SIG_DFL: usize = 0;
const KERNEL_SIG_IGN: usize = 1;

/// Reads the disposition of `signum` and, if `new` is given, replaces it. Returns
/// the previous disposition.
///
/// Only [`Disposition::Default`] and [`Disposition::Ignore`] can be installed; a
/// handler is refused with `EINVAL` because Slopinux has no asynchronous handlers
/// (use [`signalfd`]). `EINVAL` is also the error for SIGKILL, SIGSTOP and numbers
/// outside `1..=64`.
pub fn sigaction(signum: i32, new: Option<Disposition>) -> Result<Disposition> {
    if !valid_signal(signum) {
        return Err(Errno::EINVAL);
    }
    let mut new_action = KernelSigaction { handler: KERNEL_SIG_DFL, flags: 0, restorer: 0, mask: 0 };
    let mut old_action = KernelSigaction { handler: KERNEL_SIG_DFL, flags: 0, restorer: 0, mask: 0 };
    let new_ptr = match new {
        None => core::ptr::null(),
        Some(Disposition::Default) => &new_action as *const KernelSigaction,
        Some(Disposition::Ignore) => {
            new_action.handler = KERNEL_SIG_IGN;
            &new_action as *const KernelSigaction
        }
        Some(Disposition::Handler(_)) => return Err(Errno::EINVAL),
    };
    // SAFETY: both structures have the kernel's layout and outlive the call.
    check(unsafe {
        syscall4(
            SYS_RT_SIGACTION,
            signum as usize,
            new_ptr as usize,
            &mut old_action as *mut KernelSigaction as usize,
            SIGSET_SIZE,
        )
    })?;
    Ok(match old_action.handler {
        KERNEL_SIG_DFL => Disposition::Default,
        KERNEL_SIG_IGN => Disposition::Ignore,
        address => Disposition::Handler(address),
    })
}
