//! printf: POSIX printf(1) with the `d i u o x X s c` conversions, flags, field
//! width and precision.
//!
//! A conversion specification is first collected from the format (flags, digits and
//! dots in any order), then interpreted the way sloplibc's printf(3) reads one
//! (C17 7.21.6.1): flags, then a width, then `.` and a precision. A specification
//! that does not have that shape, or whose width or precision exceeds INT_MAX, makes
//! the command fail with status 1 without a diagnostic; so does a field longer than
//! INT_MAX bytes. Integer arguments are 64-bit (C `long long`).

use sloplibc::errno::Errno;
use sloplibc::io;

use crate::common::{error, parse_number, usage};
use crate::text::emit_escape;
use crate::Args;

const INT_MAX: usize = 2_147_483_647;

/// A specification as printf(3) reads it.
struct Spec {
    minus: bool,
    plus: bool,
    space: bool,
    hash: bool,
    zero: bool,
    width: usize,
    /// `None` when no `.` was given.
    precision: Option<usize>,
}

/// A decimal number of at most INT_MAX at `text[*pos..]`; 0 when there are no
/// digits, `None` on overflow.
fn spec_number(text: &[u8], pos: &mut usize) -> Option<usize> {
    let mut value = 0usize;
    while let Some(&c @ b'0'..=b'9') = text.get(*pos) {
        let digit = usize::from(c - b'0');
        if value > (INT_MAX - digit) / 10 {
            return None;
        }
        value = value * 10 + digit;
        *pos += 1;
    }
    Some(value)
}

/// Interprets the collected flag/width/precision characters. `None` means
/// printf(3) would reject the specification.
fn parse_spec(text: &[u8]) -> Option<Spec> {
    let mut spec = Spec {
        minus: false,
        plus: false,
        space: false,
        hash: false,
        zero: false,
        width: 0,
        precision: None,
    };
    let mut pos = 0;
    while let Some(&c) = text.get(pos) {
        match c {
            b'-' => spec.minus = true,
            b'+' => spec.plus = true,
            b' ' => spec.space = true,
            b'#' => spec.hash = true,
            b'0' => spec.zero = true,
            _ => break,
        }
        pos += 1;
    }
    spec.width = spec_number(text, &mut pos)?;
    if text.get(pos) == Some(&b'.') {
        pos += 1;
        spec.precision = Some(spec_number(text, &mut pos)?);
    }
    // Anything left would be read as the conversion character, which is invalid.
    if pos != text.len() {
        return None;
    }
    Some(spec)
}

/// Writes `count` copies of `byte`.
fn write_repeat(stdout: &mut io::Stream, byte: u8, mut count: usize) -> Result<(), Errno> {
    let chunk = [byte; 64];
    while count > 0 {
        let step = count.min(chunk.len());
        stdout.write_all(&chunk[..step])?;
        count -= step;
    }
    Ok(())
}

/// A field made of a prefix, `zeros` zero digits and the body, padded to the width.
/// With `zero_pad`, the padding is zeros after the prefix; otherwise spaces before
/// the field, or after it with `-`. Fails with `EOVERFLOW` (before writing anything)
/// for a field longer than INT_MAX bytes.
fn emit_field(
    spec: &Spec,
    prefix: &[u8],
    zeros: usize,
    body: &[u8],
    zero_pad: bool,
) -> Result<(), Errno> {
    let length = prefix
        .len()
        .checked_add(zeros)
        .and_then(|n| n.checked_add(body.len()))
        .filter(|&n| n <= INT_MAX)
        .ok_or(Errno::EOVERFLOW)?;
    let pad = spec.width.saturating_sub(length);
    let mut stdout = io::stdout();
    if !zero_pad && !spec.minus {
        write_repeat(&mut stdout, b' ', pad)?;
    }
    stdout.write_all(prefix)?;
    if zero_pad {
        write_repeat(&mut stdout, b'0', pad)?;
    }
    write_repeat(&mut stdout, b'0', zeros)?;
    stdout.write_all(body)?;
    if !zero_pad && spec.minus {
        write_repeat(&mut stdout, b' ', pad)?;
    }
    Ok(())
}

fn emit_integer(spec: &Spec, conversion: u8, value: i64) -> Result<(), Errno> {
    let negative = matches!(conversion, b'd' | b'i') && value < 0;
    let mut magnitude = if matches!(conversion, b'd' | b'i') {
        value.unsigned_abs()
    } else {
        value as u64 // the unsigned conversions read the bits as unsigned
    };
    let base: u64 = match conversion {
        b'o' => 8,
        b'x' | b'X' => 16,
        _ => 10,
    };
    let digit_set: &[u8; 16] =
        if conversion == b'X' { b"0123456789ABCDEF" } else { b"0123456789abcdef" };
    let precision = spec.precision.unwrap_or(1);

    let mut digits = [0u8; 24]; // 22 octal digits cover 64 bits
    let mut count = 0;
    while magnitude != 0 {
        digits[digits.len() - 1 - count] = digit_set[(magnitude % base) as usize];
        magnitude /= base;
        count += 1;
    }
    // Zero has one digit, unless the precision is explicitly 0.
    if count == 0 && precision != 0 {
        digits[digits.len() - 1] = b'0';
        count = 1;
    }
    let digits = &digits[digits.len() - count..];
    let mut zeros = precision.saturating_sub(count);

    let mut prefix_buf = [0u8; 2];
    let mut prefix_len = 0;
    match conversion {
        b'd' | b'i' => {
            let sign = if negative {
                Some(b'-')
            } else if spec.plus {
                Some(b'+')
            } else if spec.space {
                Some(b' ')
            } else {
                None
            };
            if let Some(sign) = sign {
                prefix_buf[0] = sign;
                prefix_len = 1;
            }
        }
        // `#` with o: the first digit is a zero.
        b'o' if spec.hash && zeros == 0 && digits.first() != Some(&b'0') => zeros = 1,
        b'x' | b'X' if spec.hash && digits.first().is_some_and(|&d| d != b'0') => {
            prefix_buf = [b'0', conversion];
            prefix_len = 2;
        }
        _ => {}
    }
    // `0` pads after the sign or prefix, unless `-` or a precision is given.
    let zero_pad = spec.zero && !spec.minus && spec.precision.is_none();
    emit_field(spec, &prefix_buf[..prefix_len], zeros, digits, zero_pad)
}

/// The value of an integer argument; a missing argument is 0.
fn integer_argument(text: Option<&[u8]>) -> Option<i64> {
    let Some(text) = text else { return Some(0) };
    match parse_number(text) {
        Ok(value) => Some(value),
        Err(e) => {
            if e == Errno::ERANGE {
                error(&[text, b": number out of range"]);
            } else {
                error(&[text, b": invalid number"]);
            }
            None
        }
    }
}

const USAGE: &[u8] = b"FORMAT [ARG...]";

fn is_spec_char(c: u8) -> bool {
    matches!(c, b'-' | b'+' | b' ' | b'#' | b'0'..=b'9' | b'.')
}

/// One pass over the format, consuming arguments from `*arg` onwards. Sets `*stop`
/// when a `\c` escape ends all output. Returns 0, 1 after a write or argument error,
/// or the usage status 2 for a malformed format.
fn pass(args: Args, arg: &mut usize, stop: &mut bool) -> i32 {
    let format = args[1];
    let mut stdout = io::stdout();
    let mut i = 0;
    while i < format.len() && !*stop {
        let c = format[i];
        if c == b'\\' {
            i += 1;
            if i == format.len() {
                let _ = stdout.putc(b'\\');
                break;
            }
            if emit_escape(format, &mut i, stop).is_err() {
                return 1;
            }
            continue;
        }
        if c != b'%' {
            if stdout.putc(c).is_err() {
                return 1;
            }
            i += 1;
            continue;
        }
        i += 1;
        if format.get(i) == Some(&b'%') {
            i += 1;
            if stdout.putc(b'%').is_err() {
                return 1;
            }
            continue;
        }
        // At most 123 specification characters are collected; whatever follows is
        // taken as the conversion.
        let start = i;
        while i < format.len() && i - start < 123 && is_spec_char(format[i]) {
            i += 1;
        }
        let spec_text = &format[start..i];
        if format.get(i) == Some(&b'*') {
            return usage(USAGE);
        }
        while matches!(format.get(i), Some(b'h' | b'l' | b'j' | b'z' | b't')) {
            i += 1;
        }
        let Some(&conversion) = format.get(i) else {
            return usage(USAGE);
        };
        i += 1;
        let operand = args.get(*arg).copied();
        match conversion {
            b'd' | b'i' | b'u' | b'o' | b'x' | b'X' => {
                let Some(value) = integer_argument(operand) else { return 1 };
                if operand.is_some() {
                    *arg += 1;
                }
                let Some(spec) = parse_spec(spec_text) else { return 1 };
                if emit_integer(&spec, conversion, value).is_err() {
                    return 1;
                }
            }
            b's' => {
                let text = operand.unwrap_or(b"");
                if operand.is_some() {
                    *arg += 1;
                }
                let Some(spec) = parse_spec(spec_text) else { return 1 };
                let shown = match spec.precision {
                    Some(p) if p < text.len() => &text[..p],
                    _ => text,
                };
                if emit_field(&spec, b"", 0, shown, false).is_err() {
                    return 1;
                }
            }
            b'c' => {
                let text = operand.unwrap_or(b"");
                if operand.is_some() {
                    *arg += 1;
                }
                // An empty argument prints nothing, not even the padding.
                if let Some(&first) = text.first() {
                    let Some(spec) = parse_spec(spec_text) else { return 1 };
                    if emit_field(&spec, b"", 0, &[first], false).is_err() {
                        return 1;
                    }
                }
            }
            _ => return usage(USAGE),
        }
    }
    0
}

/// POSIX printf: the format is reused until every argument is consumed. A pass that
/// consumes no argument (a format without conversions) or a `\c` escape ends output.
pub fn printf(args: Args) -> i32 {
    if args.len() < 2 {
        return usage(USAGE);
    }
    let mut arg = 2;
    let mut stop = false;
    loop {
        let before = arg;
        let status = pass(args, &mut arg, &mut stop);
        if status != 0 {
            return status;
        }
        if stop || arg >= args.len() || arg == before {
            return 0;
        }
    }
}
