//! Output on file descriptors, with errors reported instead of ignored.
//!
//! Rust programs do not use the C stdio buffers. [`write_all`] writes a whole byte
//! slice; [`out`] and [`err`] format into a fixed buffer on the stack and write it out
//! when it fills and at the end, so a line is one `write` unless it is long.

use core::fmt;

use crate::ffi;

/// A failed call: the `errno` value it reported.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Errno(pub i32);

impl Errno {
    /// The current `errno`, as left by the last failed C call.
    pub fn last() -> Errno {
        Errno(ffi::errno())
    }
}

/// Writes all of `bytes` to `fd`, retrying after `EINTR` and short writes. A write
/// that reports no progress is `EIO`.
pub fn write_all(fd: i32, mut bytes: &[u8]) -> Result<(), Errno> {
    while !bytes.is_empty() {
        // SAFETY: `bytes` is valid for reading for its whole length during the call.
        let n = unsafe { ffi::write(fd, bytes.as_ptr().cast(), bytes.len()) };
        if n < 0 {
            let error = Errno::last();
            if error.0 == ffi::EINTR {
                continue;
            }
            return Err(error);
        }
        let written = usize::try_from(n).unwrap_or(0);
        if written == 0 || written > bytes.len() {
            return Err(Errno(ffi::EIO));
        }
        bytes = &bytes[written..];
    }
    Ok(())
}

const BUFFER: usize = 512;

/// Formats into a stack buffer and writes it to a descriptor; keeps the first error.
struct FdWriter {
    fd: i32,
    len: usize,
    buf: [u8; BUFFER],
    error: Option<Errno>,
}

impl FdWriter {
    fn flush(&mut self) {
        if self.len > 0 && self.error.is_none() {
            if let Err(e) = write_all(self.fd, &self.buf[..self.len]) {
                self.error = Some(e);
            }
        }
        self.len = 0;
    }
}

impl fmt::Write for FdWriter {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let mut bytes = s.as_bytes();
        while !bytes.is_empty() {
            if self.len == BUFFER {
                self.flush();
            }
            if self.error.is_some() {
                return Err(fmt::Error);
            }
            let take = bytes.len().min(BUFFER - self.len);
            self.buf[self.len..self.len + take].copy_from_slice(&bytes[..take]);
            self.len += take;
            bytes = &bytes[take..];
        }
        Ok(())
    }
}

/// Writes formatted text to `fd`.
pub fn write_fmt(fd: i32, args: fmt::Arguments<'_>) -> Result<(), Errno> {
    let mut writer = FdWriter { fd, len: 0, buf: [0; BUFFER], error: None };
    let formatted = fmt::write(&mut writer, args);
    writer.flush();
    match (writer.error, formatted) {
        (Some(e), _) => Err(e),
        // A formatting trait implementation failed without an I/O error.
        (None, Err(_)) => Err(Errno(ffi::EIO)),
        (None, Ok(())) => Ok(()),
    }
}

/// Writes formatted text to standard output.
pub fn out(args: fmt::Arguments<'_>) -> Result<(), Errno> {
    write_fmt(1, args)
}

/// Writes formatted text to standard error.
pub fn err(args: fmt::Arguments<'_>) -> Result<(), Errno> {
    write_fmt(2, args)
}

/// `outln!(...)`: a formatted line on standard output; evaluates to `Result<(), Errno>`.
#[macro_export]
macro_rules! outln {
    ($($arg:tt)*) => {
        $crate::io::out(format_args!("{}\n", format_args!($($arg)*)))
    };
}

/// `errln!(...)`: a formatted line on standard error; evaluates to `Result<(), Errno>`.
#[macro_export]
macro_rules! errln {
    ($($arg:tt)*) => {
        $crate::io::err(format_args!("{}\n", format_args!($($arg)*)))
    };
}
