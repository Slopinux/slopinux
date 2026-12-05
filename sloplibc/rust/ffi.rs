//! Declarations of the C sloplibc functions Rust code uses (D-065).
//!
//! Written by hand from `sloplibc/include/`; keep each one identical to its header.
//! The POSIX-style functions return -1 and set `errno`; read it with [`errno()`].

#![allow(non_camel_case_types)]

pub type c_char = i8;
pub type c_int = i32;
pub type c_uint = u32;
pub type pid_t = i32;
pub type size_t = usize;
pub type ssize_t = isize;
pub use core::ffi::c_void;

/// `errno.h`: the values Rust code tests for. x86_64 Linux numbers (D-006).
pub const EINTR: c_int = 4;
pub const EIO: c_int = 5;
pub const EBADF: c_int = 9;
pub const ENOMEM: c_int = 12;

/// `sys/reboot.h`
pub const SLOP_REBOOT_POWER_OFF: c_uint = 0x4321_fedc;

extern "C" {
    /// `errno.h`. Slopinux processes are single-threaded.
    #[link_name = "errno"]
    static mut ERRNO: c_int;

    // stdlib.h
    pub fn malloc(size: size_t) -> *mut c_void;
    pub fn realloc(ptr: *mut c_void, size: size_t) -> *mut c_void;
    pub fn free(ptr: *mut c_void);
    pub fn exit(status: c_int) -> !;
    pub fn abort() -> !;

    // string.h
    pub fn strlen(s: *const c_char) -> size_t;

    // unistd.h
    pub fn read(fd: c_int, buf: *mut c_void, count: size_t) -> ssize_t;
    pub fn write(fd: c_int, buf: *const c_void, count: size_t) -> ssize_t;
    pub fn close(fd: c_int) -> c_int;
    pub fn getpid() -> pid_t;

    // sys/reboot.h
    pub fn slop_reboot(cmd: c_uint) -> c_int;
}

/// The current value of `errno`.
pub fn errno() -> c_int {
    // SAFETY: a plain read of an initialised C `int`; the process has one thread and
    // no asynchronous signal handler writes it (signals are taken through signalfd).
    unsafe { core::ptr::addr_of!(ERRNO).read() }
}
