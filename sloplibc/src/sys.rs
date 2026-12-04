//! System information and control: `uname`, the kernel log and `reboot`.

use core::mem::{size_of, MaybeUninit};

use crate::arch::{syscall1, syscall3, syscall4, SYS_REBOOT, SYS_SYSLOG, SYS_UNAME};
use crate::cstr::until_nul;
use crate::errno::{check, Result};

/// `struct utsname` from uname(2) on x86_64: six NUL-terminated fields of 65 bytes.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct Utsname {
    sysname: [u8; 65],
    nodename: [u8; 65],
    release: [u8; 65],
    version: [u8; 65],
    machine: [u8; 65],
    domainname: [u8; 65],
}

const _: () = assert!(size_of::<Utsname>() == 390);

impl Utsname {
    pub fn sysname(&self) -> &[u8] {
        until_nul(&self.sysname)
    }
    pub fn nodename(&self) -> &[u8] {
        until_nul(&self.nodename)
    }
    pub fn release(&self) -> &[u8] {
        until_nul(&self.release)
    }
    pub fn version(&self) -> &[u8] {
        until_nul(&self.version)
    }
    pub fn machine(&self) -> &[u8] {
        until_nul(&self.machine)
    }
    pub fn domainname(&self) -> &[u8] {
        until_nul(&self.domainname)
    }
}

/// Name and version of the running kernel.
pub fn uname() -> Result<Utsname> {
    let mut uts = MaybeUninit::<Utsname>::zeroed();
    // SAFETY: the kernel fills the 390-byte structure on success.
    check(unsafe { syscall1(SYS_UNAME, uts.as_mut_ptr() as usize) })?;
    // SAFETY: zero-initialised, then filled; every bit pattern is a valid Utsname.
    Ok(unsafe { uts.assume_init() })
}

// Kernel log actions (syslog(2), D-006).
pub const KLOG_ACTION_CLOSE: i32 = 0;
pub const KLOG_ACTION_OPEN: i32 = 1;
pub const KLOG_ACTION_READ: i32 = 2;
pub const KLOG_ACTION_READ_ALL: i32 = 3;
pub const KLOG_ACTION_READ_CLEAR: i32 = 4;
pub const KLOG_ACTION_CLEAR: i32 = 5;
pub const KLOG_ACTION_CONSOLE_OFF: i32 = 6;
pub const KLOG_ACTION_CONSOLE_ON: i32 = 7;
pub const KLOG_ACTION_CONSOLE_LEVEL: i32 = 8;
pub const KLOG_ACTION_SIZE_UNREAD: i32 = 9;
pub const KLOG_ACTION_SIZE_BUFFER: i32 = 10;

/// Kernel log control (syslog(2), named klogctl to avoid confusion with a logging
/// API). `buf` receives data for the read actions; for the others pass `None` and
/// put the action's integer argument in `len`. Returns the action's non-negative
/// result.
pub fn klogctl(action: i32, buf: Option<&mut [u8]>, len: i32) -> Result<usize> {
    let (ptr, len) = match buf {
        Some(buf) => (buf.as_mut_ptr() as usize, buf.len().min(i32::MAX as usize)),
        None => (0, len as usize),
    };
    // SAFETY: the kernel writes at most `len` bytes into the buffer, if one is given.
    check(unsafe { syscall3(SYS_SYSLOG, action as usize, ptr, len) })
}

// reboot(2) magic values and commands. Reference: reboot(2) and the kernel's
// SYSCALL_DEFINE4(reboot) implementation.
const REBOOT_MAGIC1: usize = 0xfee1_dead;
const REBOOT_MAGIC2: usize = 672_274_793;
pub const REBOOT_RESTART: u32 = 0x0123_4567;
pub const REBOOT_HALT: u32 = 0xcdef_0123;
pub const REBOOT_POWER_OFF: u32 = 0x4321_fedc;

/// Reboots, halts or powers off the machine. `cmd` is one of the `REBOOT_*`
/// commands; sloplibc supplies the kernel's magic values. Returns only on failure.
pub fn reboot(cmd: u32) -> Result<()> {
    // SAFETY: reboot takes four integers.
    check(unsafe { syscall4(SYS_REBOOT, REBOOT_MAGIC1, REBOOT_MAGIC2, cmd as usize, 0) })
        .map(|_| ())
}
