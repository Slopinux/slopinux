//! C-style formatted output (`printf` formats), D-015.
//!
//! Slopinux programs normally format with `core::fmt` ([`crate::print!`] and
//! friends). This module is for output whose format is a C `printf` format: it
//! implements that conversion language on byte strings, including exact, correctly
//! rounded floating point (C17 7.21.6, POSIX fprintf(3p)).
//!
//! Supported: flags `-+ #0`, width and precision (digits or `*`), lengths
//! `hh h l ll j z t`, conversions `d i u o x X c s p %`, and `f F e E g G a A` for
//! `f64` (exact, rounded half to even; `l` is accepted and ignored). `%n`, wide
//! characters (`%lc`, `%ls`) and `L` are not supported.
//!
//! Arguments are a slice of [`Arg`]:
//!
//! - `d i u o x X` and `c` take any of [`Arg::Int`], [`Arg::Uint`] and
//!   [`Arg::Char`], as C passes every such value as a promoted integer. The value is
//!   converted to the type the length modifier names (`int` or `unsigned` without
//!   one, `char` for `c`), keeping the low bits: `%hhd` of 300 prints 44.
//! - `s` takes [`Arg::Str`] and writes the slice, or its first *precision* bytes. A
//!   NUL byte is a byte like any other, in the format as well.
//! - `p` takes [`Arg::Ptr`] and prints `0x` and lowercase hexadecimal (`0x0` for 0).
//! - `f F e E g G a A` take [`Arg::Float`].
//! - `*` takes an integer argument. A negative width is the `-` flag with a positive
//!   width; a negative precision is as if the precision were omitted.
//!
//! Errors, as [`Errno`](crate::Errno) values:
//!
//! - `EINVAL`: an unsupported or malformed conversion, a conversion without an
//!   argument, or an argument of the wrong kind. The whole format and argument list
//!   are checked first, so nothing has been produced. Arguments beyond those the
//!   format uses are ignored.
//! - `EOVERFLOW`: a width or precision above [`MAX_LEN`], or a result longer than
//!   that. The length of each conversion is known before it is written, so the
//!   conversion that would pass the limit is not produced (a stream never gets 2 GiB
//!   of padding first); what came before it has been.
//! - Whatever the sink reports: a stream's write error, `ENOMEM` for a vector.

mod decimal;
mod engine;
mod float;
mod sink;
mod spec;

use alloc::vec::Vec;

use crate::errno::Result;
use crate::io::{self, Stream};

use engine::Seg;
pub use sink::Sink;

/// The longest result, and the largest width or precision: C's `INT_MAX`, which the
/// `printf` family is defined by.
pub const MAX_LEN: usize = i32::MAX as usize;

/// One argument of a format.
#[derive(Copy, Clone, Debug, PartialEq)]
pub enum Arg<'a> {
    /// A signed integer.
    Int(i64),
    /// An unsigned integer.
    Uint(u64),
    /// A byte: what `%c` writes. Counts as an integer too.
    Char(u8),
    /// A byte string, for `%s`.
    Str(&'a [u8]),
    /// An address, for `%p`.
    Ptr(usize),
    /// A double, for the floating-point conversions.
    Float(f64),
}

macro_rules! arg_from {
    ($variant:ident($to:ty): $($from:ty),*) => {
        impl From<$to> for Arg<'_> {
            fn from(value: $to) -> Self {
                Arg::$variant(value)
            }
        }
        $(impl From<$from> for Arg<'_> {
            fn from(value: $from) -> Self {
                // Lossless: the source type is no wider than the variant's.
                Arg::$variant(value as $to)
            }
        })*
    };
}

arg_from!(Int(i64): i8, i16, i32, isize);
arg_from!(Uint(u64): u16, u32, usize);
arg_from!(Char(u8):);
arg_from!(Float(f64): f32);

impl<'a> From<&'a [u8]> for Arg<'a> {
    fn from(value: &'a [u8]) -> Self {
        Arg::Str(value)
    }
}

impl<'a, const N: usize> From<&'a [u8; N]> for Arg<'a> {
    fn from(value: &'a [u8; N]) -> Self {
        Arg::Str(value)
    }
}

impl<'a> From<&'a str> for Arg<'a> {
    fn from(value: &'a str) -> Self {
        Arg::Str(value.as_bytes())
    }
}

impl<T> From<*const T> for Arg<'_> {
    fn from(value: *const T) -> Self {
        Arg::Ptr(value as usize)
    }
}

/// Formats `args` by `fmt` into `sink` and returns the number of bytes produced.
/// See the [module documentation](self) for the format language and the errors.
pub fn format(sink: &mut dyn Sink, fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    engine::format(sink, fmt, args)
}

/// Formats into `buf`, truncating: the first `buf.len()` bytes of the result are
/// stored and the rest is only counted. Returns the length of the whole result, so
/// a return value above `buf.len()` means the output was cut short and
/// `&buf[..n.min(buf.len())]` is what was stored. An empty buffer measures.
///
/// No terminating NUL is added. When the format or an argument is rejected
/// (`EINVAL`) the buffer is untouched; after `EOVERFLOW` its contents are
/// unspecified.
pub fn snprintf(buf: &mut [u8], fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    format(&mut sink::SliceSink::new(buf), fmt, args)
}

/// Appends the formatted result to `out` and returns its length. On any error `out`
/// is left as it was. Memory for the whole result is needed: a failed allocation is
/// `ENOMEM`.
pub fn sprintf(out: &mut Vec<u8>, fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    let start = out.len();
    let result = format(&mut sink::VecSink(out), fmt, args);
    if result.is_err() {
        out.truncate(start);
    }
    result
}

/// Writes the formatted result to `stream` and returns its length. A write error is
/// returned as the stream's error (its error indicator stays set); output written
/// before the error is not taken back.
pub fn fprintf(stream: &mut Stream, fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    format(&mut sink::StreamSink(stream), fmt, args)
}

/// [`fprintf`] to standard output.
pub fn printf(fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    fprintf(&mut io::stdout(), fmt, args)
}
