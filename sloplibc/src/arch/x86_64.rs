//! x86_64 Linux: process entry point, raw system calls and syscall numbers.
//!
//! Syscall numbers are defined here instead of coming from kernel UAPI headers (D-006).
//! Reference: the Linux x86_64 syscall table (arch/x86/entry/syscalls/syscall_64.tbl)
//! and the x86_64 SysV ABI for the initial process stack.
//!
//! Raw convention: the number goes in `rax`, arguments in `rdi rsi rdx r10 r8 r9`,
//! the kernel clobbers `rcx` and `r11`, and the result is a non-negative value or a
//! negative errno in `-4095..=-1`.

use core::arch::{asm, global_asm};

// The kernel enters here with rsp -> [argc][argv...][NULL][envp...][NULL][auxv...].
// The initial pointers are captured before the stack is aligned; the Rust startup
// routine takes over and never returns.
global_asm!(
    ".section .text._start,\"ax\",@progbits",
    ".globl _start",
    ".type _start, @function",
    "_start:",
    "xor ebp, ebp",                // mark the innermost stack frame
    "mov rdi, [rsp]",              // argc
    "lea rsi, [rsp + 8]",          // argv
    "lea rdx, [rsp + rdi*8 + 16]", // envp = argv + argc + 1
    "and rsp, -16",                // SysV: 16-byte alignment before a call
    "call {start_main}",
    "hlt",                         // start_main never returns
    ".size _start, . - _start",
    start_main = sym crate::rt::start_main,
);

pub const SYS_READ: usize = 0;
pub const SYS_WRITE: usize = 1;
pub const SYS_OPEN: usize = 2;
pub const SYS_CLOSE: usize = 3;
pub const SYS_STAT: usize = 4;
pub const SYS_FSTAT: usize = 5;
pub const SYS_LSTAT: usize = 6;
pub const SYS_POLL: usize = 7;
pub const SYS_LSEEK: usize = 8;
pub const SYS_BRK: usize = 12;
pub const SYS_RT_SIGACTION: usize = 13;
pub const SYS_RT_SIGPROCMASK: usize = 14;
pub const SYS_IOCTL: usize = 16;
pub const SYS_ACCESS: usize = 21;
pub const SYS_DUP2: usize = 33;
pub const SYS_NANOSLEEP: usize = 35;
pub const SYS_GETPID: usize = 39;
pub const SYS_SOCKET: usize = 41;
pub const SYS_CONNECT: usize = 42;
pub const SYS_ACCEPT: usize = 43;
pub const SYS_SENDTO: usize = 44;
pub const SYS_RECVFROM: usize = 45;
pub const SYS_SHUTDOWN: usize = 48;
pub const SYS_BIND: usize = 49;
pub const SYS_LISTEN: usize = 50;
pub const SYS_SOCKETPAIR: usize = 53;
pub const SYS_FORK: usize = 57;
pub const SYS_EXECVE: usize = 59;
pub const SYS_WAIT4: usize = 61;
pub const SYS_KILL: usize = 62;
pub const SYS_UNAME: usize = 63;
pub const SYS_FCNTL: usize = 72;
pub const SYS_FLOCK: usize = 73;
pub const SYS_GETCWD: usize = 79;
pub const SYS_CHDIR: usize = 80;
pub const SYS_RENAME: usize = 82;
pub const SYS_MKDIR: usize = 83;
pub const SYS_RMDIR: usize = 84;
pub const SYS_LINK: usize = 86;
pub const SYS_UNLINK: usize = 87;
pub const SYS_SYMLINK: usize = 88;
pub const SYS_READLINK: usize = 89;
pub const SYS_CHMOD: usize = 90;
pub const SYS_CHOWN: usize = 92;
pub const SYS_UMASK: usize = 95;
pub const SYS_TIMES: usize = 100;
pub const SYS_GETUID: usize = 102;
pub const SYS_SYSLOG: usize = 103;
pub const SYS_GETGID: usize = 104;
pub const SYS_SETPGID: usize = 109;
pub const SYS_GETPGRP: usize = 111;
pub const SYS_SETSID: usize = 112;
pub const SYS_MKNOD: usize = 133;
pub const SYS_STATFS: usize = 137;
pub const SYS_FSTATFS: usize = 138;
pub const SYS_SYNC: usize = 162;
pub const SYS_MOUNT: usize = 165;
pub const SYS_UMOUNT2: usize = 166;
pub const SYS_REBOOT: usize = 169;
pub const SYS_GETTID: usize = 186;
pub const SYS_GETDENTS64: usize = 217;
pub const SYS_CLOCK_GETTIME: usize = 228;
pub const SYS_EXIT_GROUP: usize = 231;
pub const SYS_TGKILL: usize = 234;
pub const SYS_UTIMENSAT: usize = 280;
pub const SYS_ACCEPT4: usize = 288;
pub const SYS_SIGNALFD4: usize = 289;
pub const SYS_PIPE2: usize = 293;
pub const SYS_MEMFD_CREATE: usize = 319;

/// The raw system call with six arguments. Returns the kernel's result unchanged
/// (a negative errno in `-4095..=-1` on failure).
///
/// # Safety
///
/// The caller must uphold whatever the requested system call demands of its
/// arguments (valid pointers and lengths, descriptors it owns, and so on).
#[inline]
pub unsafe fn syscall6(
    number: usize,
    a1: usize,
    a2: usize,
    a3: usize,
    a4: usize,
    a5: usize,
    a6: usize,
) -> isize {
    let ret: isize;
    // SAFETY: the instruction follows the documented kernel convention; the caller
    // vouches for the arguments.
    unsafe {
        asm!(
            "syscall",
            inlateout("rax") number as isize => ret,
            in("rdi") a1,
            in("rsi") a2,
            in("rdx") a3,
            in("r10") a4,
            in("r8") a5,
            in("r9") a6,
            lateout("rcx") _,
            lateout("r11") _,
            options(nostack),
        );
    }
    ret
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall0(number: usize) -> isize {
    unsafe { syscall6(number, 0, 0, 0, 0, 0, 0) }
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall1(number: usize, a1: usize) -> isize {
    unsafe { syscall6(number, a1, 0, 0, 0, 0, 0) }
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall2(number: usize, a1: usize, a2: usize) -> isize {
    unsafe { syscall6(number, a1, a2, 0, 0, 0, 0) }
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall3(number: usize, a1: usize, a2: usize, a3: usize) -> isize {
    unsafe { syscall6(number, a1, a2, a3, 0, 0, 0) }
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall4(number: usize, a1: usize, a2: usize, a3: usize, a4: usize) -> isize {
    unsafe { syscall6(number, a1, a2, a3, a4, 0, 0) }
}

/// # Safety
/// See [`syscall6`].
#[inline]
pub unsafe fn syscall5(
    number: usize,
    a1: usize,
    a2: usize,
    a3: usize,
    a4: usize,
    a5: usize,
) -> isize {
    unsafe { syscall6(number, a1, a2, a3, a4, a5, 0) }
}
