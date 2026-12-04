//! Diagnostics and builtin output. Shell strings are arbitrary bytes, so messages are
//! assembled as bytes: a diagnostic reaches standard error in a single `write(2)`
//! (lines from concurrent processes do not mix), and builtin output goes through
//! the buffered standard output, which is flushed after every builtin.

use alloc::vec::Vec;
use core::fmt::{self, Write};

use sloplibc::errno::Errno;
use sloplibc::{fd, io};

/// Something that can be part of a message.
pub trait Part {
    fn add(&self, out: &mut Vec<u8>);
}

impl Part for [u8] {
    fn add(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(self);
    }
}

impl<const N: usize> Part for [u8; N] {
    fn add(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(self);
    }
}

impl Part for Vec<u8> {
    fn add(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(self);
    }
}

impl Part for str {
    fn add(&self, out: &mut Vec<u8>) {
        out.extend_from_slice(self.as_bytes());
    }
}

impl<T: Part + ?Sized> Part for &T {
    fn add(&self, out: &mut Vec<u8>) {
        (**self).add(out);
    }
}

/// Formats a value with `Display` (numbers, errno texts).
struct Collect<'a>(&'a mut Vec<u8>);

impl Write for Collect<'_> {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        self.0.extend_from_slice(s.as_bytes());
        Ok(())
    }
}

macro_rules! display_part {
    ($($t:ty),*) => {
        $(impl Part for $t {
            fn add(&self, out: &mut Vec<u8>) {
                let _ = write!(Collect(out), "{}", self);
            }
        })*
    };
}

display_part!(Errno, i32, i64, u32, u64, usize);

/// One byte, as a character of the message.
pub struct Byte(pub u8);

impl Part for Byte {
    fn add(&self, out: &mut Vec<u8>) {
        out.push(self.0);
    }
}

/// Writes a finished message to standard error; errors cannot be reported.
pub fn emit(message: &[u8]) {
    let _ = fd::write_all(fd::STDERR, message);
}

/// Writes bytes to the buffered standard output.
pub fn stdout(bytes: &[u8]) -> Result<(), ()> {
    io::stdout().write_all(bytes).map_err(|_| ())
}

/// Flushes standard output; false if pending output could not be written.
pub fn flush_stdout() -> bool {
    io::stdout().flush().is_ok()
}

/// `slopsh: ` followed by the parts and a newline, in one write to standard error.
#[macro_export]
macro_rules! say {
    ($($part:expr),* $(,)?) => {{
        let mut message: ::alloc::vec::Vec<u8> = ::alloc::vec::Vec::new();
        message.extend_from_slice(b"slopsh: ");
        $( $crate::diag::Part::add(&$part, &mut message); )*
        message.push(b'\n');
        $crate::diag::emit(&message);
    }};
}

/// The parts, without prefix or newline, in one write to standard error.
#[macro_export]
macro_rules! err_raw {
    ($($part:expr),* $(,)?) => {{
        let mut message: ::alloc::vec::Vec<u8> = ::alloc::vec::Vec::new();
        $( $crate::diag::Part::add(&$part, &mut message); )*
        $crate::diag::emit(&message);
    }};
}

/// The parts to standard output; `Err(())` if the stream failed.
#[macro_export]
macro_rules! out {
    ($($part:expr),* $(,)?) => {{
        let mut message: ::alloc::vec::Vec<u8> = ::alloc::vec::Vec::new();
        $( $crate::diag::Part::add(&$part, &mut message); )*
        $crate::diag::stdout(&message)
    }};
}
