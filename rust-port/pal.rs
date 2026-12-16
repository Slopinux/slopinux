use crate::io as std_io;

unsafe extern "C" {
    fn slop_std_init() -> i32;
    fn slop_std_exit(code: i32) -> !;
}

pub fn exit(code: i32) -> ! {
    // SAFETY: sloplibc exit runs registered handlers and never returns.
    unsafe { slop_std_exit(code) }
}

// SAFETY: called once by the Rust runtime before main.
pub unsafe fn init(argc: isize, argv: *const *const u8, _sigpipe: u8) {
    // SAFETY: single-threaded startup reserves standard fds and ignores SIGPIPE.
    if unsafe { slop_std_init() } != 0 { abort_internal(); }
    // SAFETY: the initial argv table lives for the whole process.
    unsafe { crate::sys::args::init(argc, argv) };
}

// SAFETY: called once during runtime cleanup.
pub unsafe fn cleanup() {}

#[allow(dead_code)]
pub fn unsupported<T>() -> std_io::Result<T> {
    Err(unsupported_err())
}

#[allow(dead_code)]
pub fn unsupported_err() -> std_io::Error {
    std_io::Error::UNSUPPORTED_PLATFORM
}

pub fn abort_internal() -> ! {
    core::intrinsics::abort()
}
