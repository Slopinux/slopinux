//! Parsing of one conversion specification:
//! `%[flags][width][.precision][length]conversion` (C17 7.21.6.1).

use super::MAX_LEN;
use crate::errno::{Errno, Result};

// Flags.
pub(super) const FL_MINUS: u8 = 0x01;
pub(super) const FL_PLUS: u8 = 0x02;
pub(super) const FL_SPACE: u8 = 0x04;
pub(super) const FL_HASH: u8 = 0x08;
pub(super) const FL_ZERO: u8 = 0x10;

/// A length modifier.
#[derive(Copy, Clone, PartialEq, Eq)]
pub(super) enum Length {
    None,
    Hh,
    H,
    L,
    Ll,
    J,
    Z,
    T,
}

/// A width or precision as written in the format.
#[derive(Copy, Clone, PartialEq, Eq)]
pub(super) enum Count {
    /// Decimal digits (none at all counts as 0).
    Value(usize),
    /// `*`: taken from the argument list.
    Star,
}

/// A conversion specification as written.
pub(super) struct Spec {
    pub flags: u8,
    pub width: Count,
    /// `None` when there is no `.`.
    pub precision: Option<Count>,
    pub length: Length,
    pub conv: u8,
}

/// A specification with `*` resolved: what one conversion is formatted with.
pub(super) struct Field {
    pub flags: u8,
    pub width: usize,
    pub precision: Option<usize>,
    pub length: Length,
    pub conv: u8,
}

impl Field {
    pub fn has(&self, flag: u8) -> bool {
        self.flags & flag != 0
    }
}

/// Reads a decimal number at `s[*pos..]`; `EOVERFLOW` if it exceeds `MAX_LEN`.
fn parse_number(s: &[u8], pos: &mut usize) -> Result<usize> {
    let mut value: usize = 0;
    while let Some(&c) = s.get(*pos) {
        if !c.is_ascii_digit() {
            break;
        }
        let digit = usize::from(c - b'0');
        if value > (MAX_LEN - digit) / 10 {
            return Err(Errno::EOVERFLOW);
        }
        value = value * 10 + digit;
        *pos += 1;
    }
    Ok(value)
}

/// Parses the conversion specification at the start of `s`, which is the format just
/// after a `%`. Returns the specification and the number of bytes it occupies.
///
/// Fails with `EINVAL` for an unsupported or malformed specification (`%n`, `L`,
/// wide characters, an unknown conversion, the end of the format) and with
/// `EOVERFLOW` for a width or precision above `MAX_LEN`.
pub(super) fn parse(s: &[u8]) -> Result<(Spec, usize)> {
    let mut pos = 0;
    let mut flags = 0;

    while let Some(&c) = s.get(pos) {
        flags |= match c {
            b'-' => FL_MINUS,
            b'+' => FL_PLUS,
            b' ' => FL_SPACE,
            b'#' => FL_HASH,
            b'0' => FL_ZERO,
            _ => break,
        };
        pos += 1;
    }

    let width = if s.get(pos) == Some(&b'*') {
        pos += 1;
        Count::Star
    } else {
        Count::Value(parse_number(s, &mut pos)?)
    };

    let mut precision = None;
    if s.get(pos) == Some(&b'.') {
        pos += 1;
        precision = Some(if s.get(pos) == Some(&b'*') {
            pos += 1;
            Count::Star
        } else {
            Count::Value(parse_number(s, &mut pos)?)
        });
    }

    let mut length = Length::None;
    match s.get(pos) {
        Some(b'h') => {
            pos += 1;
            length = Length::H;
            if s.get(pos) == Some(&b'h') {
                length = Length::Hh;
                pos += 1;
            }
        }
        Some(b'l') => {
            pos += 1;
            length = Length::L;
            if s.get(pos) == Some(&b'l') {
                length = Length::Ll;
                pos += 1;
            }
        }
        Some(b'j') => {
            length = Length::J;
            pos += 1;
        }
        Some(b'z') => {
            length = Length::Z;
            pos += 1;
        }
        Some(b't') => {
            length = Length::T;
            pos += 1;
        }
        _ => {}
    }

    // The end of the format is not a conversion.
    let conv = *s.get(pos).ok_or(Errno::EINVAL)?;
    match conv {
        b'd' | b'i' | b'u' | b'o' | b'x' | b'X' => {}
        b'f' | b'F' | b'e' | b'E' | b'g' | b'G' | b'a' | b'A' => {
            // 'l' has no effect on these (C17 7.21.6.1p7); others, and L, are
            // rejected.
            if length != Length::None && length != Length::L {
                return Err(Errno::EINVAL);
            }
        }
        b'c' | b's' | b'p' => {
            // Wide characters and %hp are not supported.
            if length != Length::None {
                return Err(Errno::EINVAL);
            }
        }
        b'%' => {
            // Only the bare "%%" is a valid specification.
            if pos != 0 {
                return Err(Errno::EINVAL);
            }
        }
        // %n, %L..., unknown.
        _ => return Err(Errno::EINVAL),
    }
    Ok((Spec { flags, width, precision, length, conv }, pos + 1))
}
