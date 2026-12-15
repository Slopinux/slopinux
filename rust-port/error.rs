use crate::{ffi::CStr, fmt, io::ErrorKind};

unsafe extern "C" {
    fn __errno_location() -> *mut i32;
    fn strerror(code: i32) -> *const i8;
}

pub fn errno() -> i32 {
    // SAFETY: sloplibc installs TLS before entry on every thread.
    unsafe { *__errno_location() }
}

pub fn is_interrupted(code: i32) -> bool {
    code == 4
}

pub fn decode_error_kind(code: i32) -> ErrorKind {
    match code {
        1 | 13 => ErrorKind::PermissionDenied,
        2 => ErrorKind::NotFound,
        4 => ErrorKind::Interrupted,
        11 => ErrorKind::WouldBlock,
        12 => ErrorKind::OutOfMemory,
        17 => ErrorKind::AlreadyExists,
        20 => ErrorKind::NotADirectory,
        21 => ErrorKind::IsADirectory,
        22 => ErrorKind::InvalidInput,
        28 => ErrorKind::StorageFull,
        32 => ErrorKind::BrokenPipe,
        95 => ErrorKind::Unsupported,
        110 => ErrorKind::TimedOut,
        _ => ErrorKind::Uncategorized,
    }
}

pub fn format_error(code: i32, f: &mut fmt::Formatter<'_>) -> fmt::Result {
    // SAFETY: strerror returns a terminated literal or a per-thread buffer.
    // Copy before formatting, which can re-enter strerror.
    let text = unsafe { CStr::from_ptr(strerror(code)) }.to_string_lossy().into_owned();
    f.write_str(&text)
}
