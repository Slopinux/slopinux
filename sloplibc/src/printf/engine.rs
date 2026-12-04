//! The formatter: checks a format against its arguments, then lays out each
//! conversion and hands it to the sink.
//!
//! Every conversion is laid out as segments whose total length is known before any
//! of it is written, so a result that would pass [`MAX_LEN`] fails with `EOVERFLOW`
//! first.

use core::slice;

use super::float::{format_double, FloatOut};
use super::spec::{self, Count, Field, Length, Spec, FL_HASH, FL_MINUS, FL_PLUS, FL_SPACE, FL_ZERO};
use super::{Arg, Sink, MAX_LEN};
use crate::errno::{Errno, Result};

/// One piece of a formatted field. A field is a few pieces; width padding is added
/// around them.
pub(super) enum Seg<'a> {
    Bytes(&'a [u8]),
    /// So many copies of one byte.
    Fill(u8, usize),
}

impl Seg<'_> {
    fn len(&self) -> usize {
        match *self {
            Seg::Bytes(bytes) => bytes.len(),
            Seg::Fill(_, count) => count,
        }
    }
}

/// The value of an argument used where C expects an integer, as 64 bits in two's
/// complement.
fn integer_bits(arg: &Arg<'_>) -> Option<u64> {
    match *arg {
        Arg::Int(v) => Some(v as u64),
        Arg::Uint(v) => Some(v),
        Arg::Char(c) => Some(u64::from(c)),
        _ => None,
    }
}

/// The value of an argument that supplies a `*` width or precision. An unsigned
/// value too large for `i64` saturates; it is far above [`MAX_LEN`] either way.
fn star_value(arg: &Arg<'_>) -> Option<i64> {
    match *arg {
        Arg::Int(v) => Some(v),
        Arg::Uint(v) => Some(i64::try_from(v).unwrap_or(i64::MAX)),
        Arg::Char(c) => Some(i64::from(c)),
        _ => None,
    }
}

/// Whether `arg` is of the kind conversion `conv` formats.
fn arg_fits(arg: &Arg<'_>, conv: u8) -> bool {
    match conv {
        b'd' | b'i' | b'u' | b'o' | b'x' | b'X' | b'c' => integer_bits(arg).is_some(),
        b's' => matches!(arg, Arg::Str(_)),
        b'p' => matches!(arg, Arg::Ptr(_)),
        _ => matches!(arg, Arg::Float(_)),
    }
}

/// Splits `fmt` at its first `%`: the literal text before it and, if there is one,
/// the format after it.
fn split_literal(fmt: &[u8]) -> (&[u8], Option<&[u8]>) {
    match fmt.iter().position(|&b| b == b'%') {
        Some(at) => (&fmt[..at], Some(&fmt[at + 1..])),
        None => (fmt, None),
    }
}

/// Checks the whole format and that every conversion has an argument of its kind.
/// A malformed format is reported in preference to an argument mismatch.
fn validate(fmt: &[u8], args: &[Arg<'_>]) -> Result<()> {
    let mut args = args.iter();
    let mut matched = true;
    let mut rest = fmt;

    while let (_, Some(after)) = split_literal(rest) {
        let (spec, used) = spec::parse(after)?;
        rest = &after[used..];

        if spec.width == Count::Star {
            matched &= args.next().and_then(star_value).is_some();
        }
        if spec.precision == Some(Count::Star) {
            matched &= args.next().and_then(star_value).is_some();
        }
        if spec.conv != b'%' {
            matched &= args.next().is_some_and(|arg| arg_fits(arg, spec.conv));
        }
    }
    if matched {
        Ok(())
    } else {
        Err(Errno::EINVAL)
    }
}

struct Output<'s> {
    sink: &'s mut dyn Sink,
    /// Bytes produced so far, whether the sink kept them or not; never above
    /// `MAX_LEN`.
    total: usize,
}

impl Output<'_> {
    /// Fails with `EOVERFLOW` if `n` more bytes would take the result past
    /// `MAX_LEN`.
    fn reserve(&self, n: usize) -> Result<()> {
        if n > MAX_LEN - self.total {
            return Err(Errno::EOVERFLOW);
        }
        Ok(())
    }

    // `emit` and `repeat` are only called for lengths that `reserve` admitted.

    fn emit(&mut self, bytes: &[u8]) -> Result<()> {
        if !bytes.is_empty() {
            self.sink.write(bytes)?;
            self.total += bytes.len();
        }
        Ok(())
    }

    fn repeat(&mut self, byte: u8, count: usize) -> Result<()> {
        if count != 0 {
            self.sink.fill(byte, count)?;
            self.total += count;
        }
        Ok(())
    }

    /// Writes one field: the segments, padded to the width. With `zero_ok` the
    /// padding is zeros inserted before segment `zero_at` (after a sign or 0x
    /// prefix); otherwise spaces, before the field or after it with '-'.
    fn field(&mut self, field: &Field, segs: &[Seg<'_>], zero_ok: bool, zero_at: usize) -> Result<()> {
        // Each segment is at most MAX_LEN bytes and there are at most six.
        let body: usize = segs.iter().map(Seg::len).sum();
        let pad = field.width.saturating_sub(body);
        self.reserve(body)?;
        self.reserve(body + pad)?;

        let left = field.has(FL_MINUS);
        if !zero_ok && !left {
            self.repeat(b' ', pad)?;
        }
        for (i, seg) in segs.iter().enumerate() {
            if zero_ok && i == zero_at {
                self.repeat(b'0', pad)?;
            }
            match *seg {
                Seg::Bytes(bytes) => self.emit(bytes)?,
                Seg::Fill(byte, count) => self.repeat(byte, count)?,
            }
        }
        if zero_ok && zero_at >= segs.len() {
            self.repeat(b'0', pad)?;
        }
        if !zero_ok && left {
            self.repeat(b' ', pad)?;
        }
        Ok(())
    }

    fn text(&mut self, field: &Field, bytes: &[u8]) -> Result<()> {
        self.field(field, &[Seg::Bytes(bytes)], false, 0)
    }

    /// d i u o x X and p: `mag` is the magnitude, `negative` its sign (d and i only).
    fn integer(&mut self, field: &Field, mut mag: u64, negative: bool) -> Result<()> {
        let conv = field.conv;
        let digitset: &[u8; 16] = if conv == b'X' { b"0123456789ABCDEF" } else { b"0123456789abcdef" };
        let base: u64 = match conv {
            b'o' => 8,
            b'x' | b'X' | b'p' => 16,
            _ => 10,
        };
        let mut digits = [0u8; 24]; // 22 octal digits cover 64 bits
        let mut start = digits.len();
        while mag != 0 {
            start -= 1;
            digits[start] = digitset[(mag % base) as usize];
            mag /= base;
        }
        let precision = field.precision.unwrap_or(1);
        // Value 0 has one digit, unless the precision is explicitly 0.
        if start == digits.len() && precision != 0 {
            start -= 1;
            digits[start] = b'0';
        }
        let digits = &digits[start..];
        let mut zeros = precision.saturating_sub(digits.len());

        let mut prefix = [0u8; 2];
        let mut nprefix = 0;
        if conv == b'd' || conv == b'i' {
            let sign = if negative {
                Some(b'-')
            } else if field.has(FL_PLUS) {
                Some(b'+')
            } else if field.has(FL_SPACE) {
                Some(b' ')
            } else {
                None
            };
            if let Some(sign) = sign {
                prefix[0] = sign;
                nprefix = 1;
            }
        } else if conv == b'o' && field.has(FL_HASH) {
            // '#' with o: the first digit is a zero.
            if zeros == 0 && digits.first() != Some(&b'0') {
                zeros = 1;
            }
        } else if conv == b'p'
            || ((conv == b'x' || conv == b'X')
                && field.has(FL_HASH)
                && digits.first().is_some_and(|&d| d != b'0'))
        {
            prefix = [b'0', if conv == b'X' { b'X' } else { b'x' }];
            nprefix = 2;
        }

        // '0' pads after the sign/prefix, unless '-' or a precision is given.
        let zero_ok = field.has(FL_ZERO) && !field.has(FL_MINUS) && field.precision.is_none();
        self.field(
            field,
            &[Seg::Bytes(&prefix[..nprefix]), Seg::Fill(b'0', zeros), Seg::Bytes(digits)],
            zero_ok,
            1,
        )
    }
}

/// Resolves `*` in a specification from the argument list.
fn resolve(spec: &Spec, args: &mut slice::Iter<'_, Arg<'_>>) -> Result<Field> {
    let mut flags = spec.flags;
    let width = match spec.width {
        Count::Value(n) => n,
        Count::Star => {
            let w = args.next().and_then(star_value).ok_or(Errno::EINVAL)?;
            // A negative width is the '-' flag and a positive width.
            if w < 0 {
                flags |= FL_MINUS;
            }
            usize::try_from(w.unsigned_abs())
                .ok()
                .filter(|&w| w <= MAX_LEN)
                .ok_or(Errno::EOVERFLOW)?
        }
    };
    let precision = match spec.precision {
        None => None,
        Some(Count::Value(n)) => Some(n),
        Some(Count::Star) => {
            let p = args.next().and_then(star_value).ok_or(Errno::EINVAL)?;
            match usize::try_from(p) {
                Err(_) => None, // negative: as if omitted
                Ok(p) if p <= MAX_LEN => Some(p),
                Ok(_) => return Err(Errno::EOVERFLOW),
            }
        }
    };
    Ok(Field { flags, width, precision, length: spec.length, conv: spec.conv })
}

/// See [`super::format`].
pub(super) fn format(sink: &mut dyn Sink, fmt: &[u8], args: &[Arg<'_>]) -> Result<usize> {
    validate(fmt, args)?;

    let mut out = Output { sink, total: 0 };
    let mut args = args.iter();
    let mut rest = fmt;

    loop {
        let (literal, after) = split_literal(rest);
        out.reserve(literal.len())?;
        out.emit(literal)?;
        let Some(after) = after else { break };
        let (spec, used) = spec::parse(after)?;
        rest = &after[used..];

        let field = resolve(&spec, &mut args)?;
        if field.conv == b'%' {
            out.reserve(1)?;
            out.emit(b"%")?;
            continue;
        }

        // `validate` matched every conversion with an argument of its kind; the
        // error arms below keep that from being a panic if the two ever disagree.
        let arg = args.next().ok_or(Errno::EINVAL)?;
        match (field.conv, arg) {
            (b'c', _) => {
                let c = integer_bits(arg).ok_or(Errno::EINVAL)? as u8;
                out.text(&field, &[c])?;
            }
            (b's', Arg::Str(s)) => {
                let n = field.precision.map_or(s.len(), |p| p.min(s.len()));
                out.text(&field, &s[..n])?;
            }
            (b'p', Arg::Ptr(p)) => out.integer(&field, *p as u64, false)?,
            (b'd' | b'i', _) => {
                let bits = integer_bits(arg).ok_or(Errno::EINVAL)?;
                // The length modifier names the type the value is converted to.
                let v = match field.length {
                    Length::Hh => i64::from(bits as i8),
                    Length::H => i64::from(bits as i16),
                    Length::None => i64::from(bits as i32),
                    _ => bits as i64, // l ll j z t are all 64 bits wide on x86_64
                };
                out.integer(&field, v.unsigned_abs(), v < 0)?;
            }
            (b'u' | b'o' | b'x' | b'X', _) => {
                let bits = integer_bits(arg).ok_or(Errno::EINVAL)?;
                let v = match field.length {
                    Length::Hh => u64::from(bits as u8),
                    Length::H => u64::from(bits as u16),
                    Length::None => u64::from(bits as u32),
                    _ => bits,
                };
                out.integer(&field, v, false)?;
            }
            (b'f' | b'F' | b'e' | b'E' | b'g' | b'G' | b'a' | b'A', Arg::Float(value)) => {
                let mut float = FloatOut::new();
                format_double(&field, *value, &mut float);
                out.field(&field, &float.segs(), float.zero_ok, 1)?;
            }
            _ => return Err(Errno::EINVAL),
        }
    }
    Ok(out.total)
}
