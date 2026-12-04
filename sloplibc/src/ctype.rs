//! Character classification for the "C" locale (D-014).
//!
//! The classes of C17 7.4.1 and of POSIX `<ctype.h>` for the POSIX locale, written as
//! range tests on ASCII codes. Bytes 128..=255 belong to no class and are never case
//! mapped: Slopinux has no locales, and a byte of a multi-byte UTF-8 sequence is not
//! a character on its own.
//!
//! These differ from the `u8::is_ascii_*` methods of `core` in two places, which is
//! why programs that follow POSIX rules use this module: [`is_space`] includes the
//! vertical tab (`is_ascii_whitespace` does not), and [`is_blank`] has no `core`
//! counterpart.

/// `A`..=`Z`.
#[inline]
pub const fn is_upper(c: u8) -> bool {
    c >= b'A' && c <= b'Z'
}

/// `a`..=`z`.
#[inline]
pub const fn is_lower(c: u8) -> bool {
    c >= b'a' && c <= b'z'
}

/// A letter.
#[inline]
pub const fn is_alpha(c: u8) -> bool {
    is_upper(c) || is_lower(c)
}

/// `0`..=`9`.
#[inline]
pub const fn is_digit(c: u8) -> bool {
    c >= b'0' && c <= b'9'
}

/// A letter or a digit.
#[inline]
pub const fn is_alnum(c: u8) -> bool {
    is_alpha(c) || is_digit(c)
}

/// A hexadecimal digit, in either case.
#[inline]
pub const fn is_xdigit(c: u8) -> bool {
    is_digit(c) || (c >= b'a' && c <= b'f') || (c >= b'A' && c <= b'F')
}

/// Space or horizontal tab.
#[inline]
pub const fn is_blank(c: u8) -> bool {
    c == b' ' || c == b'\t'
}

/// Space, `\t`, `\n`, `\v`, `\f` or `\r`.
#[inline]
pub const fn is_space(c: u8) -> bool {
    c == b' ' || (c >= b'\t' && c <= b'\r')
}

/// A control character: 0..=31 or DEL.
#[inline]
pub const fn is_cntrl(c: u8) -> bool {
    c <= 0x1f || c == 0x7f
}

/// A printing character: space through `~`.
#[inline]
pub const fn is_print(c: u8) -> bool {
    c >= 0x20 && c <= 0x7e
}

/// A printing character other than space.
#[inline]
pub const fn is_graph(c: u8) -> bool {
    c >= 0x21 && c <= 0x7e
}

/// A printing character that is neither a space, a letter nor a digit.
#[inline]
pub const fn is_punct(c: u8) -> bool {
    is_graph(c) && !is_alnum(c)
}

/// The lowercase form of an uppercase letter; any other byte unchanged.
#[inline]
pub const fn to_lower(c: u8) -> u8 {
    if is_upper(c) {
        c - b'A' + b'a'
    } else {
        c
    }
}

/// The uppercase form of a lowercase letter; any other byte unchanged.
#[inline]
pub const fn to_upper(c: u8) -> u8 {
    if is_lower(c) {
        c - b'a' + b'A'
    } else {
        c
    }
}
