//! `strftime` for the "C" locale (C17 7.27.3.5, POSIX.1-2024), D-016.
//!
//! Supported: `%a %A %b %B %c %C %d %D %e %F %g %G %h %H %I %j %m %M %n %p %r %R %s
//! %S %t %T %u %U %V %w %W %x %X %y %Y %z %Z %%`, and the `E` and `O` modifiers on
//! the conversions C allows them on (they change nothing in the "C" locale). Any
//! other conversion is copied to the output unchanged. Fields are used as given;
//! names are looked up only for in-range `wday` and `mon` ("?" otherwise), so a bad
//! `Tm` cannot make the formatter read outside its tables.

use alloc::vec::Vec;

use super::calendar::{is_leap, Tm};
use super::tz::mktime;

/// Where formatted bytes go.
trait Sink {
    fn put(&mut self, bytes: &[u8]);
    /// Something did not fit; formatting stops.
    fn full(&self) -> bool;
}

struct SliceSink<'a> {
    out: &'a mut [u8],
    len: usize,
    full: bool,
}

impl Sink for SliceSink<'_> {
    fn put(&mut self, bytes: &[u8]) {
        if self.full || bytes.len() > self.out.len() - self.len {
            self.full = true;
            return;
        }
        self.out[self.len..self.len + bytes.len()].copy_from_slice(bytes);
        self.len += bytes.len();
    }

    fn full(&self) -> bool {
        self.full
    }
}

impl Sink for Vec<u8> {
    fn put(&mut self, bytes: &[u8]) {
        self.extend_from_slice(bytes);
    }

    fn full(&self) -> bool {
        false
    }
}

/// Decimal number, at least `width` characters (the sign included), padded with
/// `pad` (b'0' or b' ') after the sign.
fn put_num(o: &mut impl Sink, value: i64, width: usize, pad: u8) {
    let mut digits = [0u8; 20];
    let mut count = 0;
    let mut rest = value.unsigned_abs();
    loop {
        digits[count] = b'0' + (rest % 10) as u8;
        count += 1;
        rest /= 10;
        if rest == 0 {
            break;
        }
    }

    // A sign, 20 digits at most, and padding only while shorter than `width` (4 at
    // most here).
    let mut buf = [0u8; 24];
    let mut n = 0;
    if value < 0 {
        buf[n] = b'-';
        n += 1;
    }
    while count + n < width {
        buf[n] = pad;
        n += 1;
    }
    while count > 0 {
        count -= 1;
        buf[n] = digits[count];
        n += 1;
    }
    o.put(&buf[..n]);
}

const WDAY_NAME: [&[u8]; 7] =
    [b"Sunday", b"Monday", b"Tuesday", b"Wednesday", b"Thursday", b"Friday", b"Saturday"];
const MON_NAME: [&[u8]; 12] = [
    b"January",
    b"February",
    b"March",
    b"April",
    b"May",
    b"June",
    b"July",
    b"August",
    b"September",
    b"October",
    b"November",
    b"December",
];

/// The name for `index`, or "?" when it is outside the table.
fn name(table: &[&'static [u8]], index: i32) -> &'static [u8] {
    usize::try_from(index).ok().and_then(|i| table.get(i).copied()).unwrap_or(b"?")
}

/// The first three letters of a name ("?" stays as it is).
fn abbreviated(name: &[u8]) -> &[u8] {
    &name[..name.len().min(3)]
}

/// ISO 8601 weeks: a year has 53 if it starts on a Thursday, or on a Wednesday in a
/// leap year. `jan1` is the weekday (0 = Sunday) of 1 January of year `y`.
fn iso_weeks(y: i64, jan1: i64) -> i64 {
    if jan1 == 4 || (jan1 == 3 && is_leap(y)) {
        53
    } else {
        52
    }
}

/// ISO week-based year and week number (`%G`, `%V`) from `year`, `yday` and `wday`.
fn iso_week(tm: &Tm) -> (i64, i64) {
    let y = i64::from(tm.year) + 1900;
    let wday = i64::from(tm.wday);
    let yday = i64::from(tm.yday);
    let wday_mon = (wday + 6).rem_euclid(7); // Monday = 0
    let jan1 = (wday - yday).rem_euclid(7);
    let week = (yday - wday_mon + 10) / 7;

    if week < 1 {
        let prev_jan1 = (jan1 - if is_leap(y - 1) { 366 } else { 365 }).rem_euclid(7);
        (y - 1, iso_weeks(y - 1, prev_jan1))
    } else if week > iso_weeks(y, jan1) {
        (y + 1, 1)
    } else {
        (y, week)
    }
}

fn conversion(o: &mut impl Sink, c: u8, tm: &Tm) {
    let year = i64::from(tm.year) + 1900;
    let wday = i64::from(tm.wday);
    let yday = i64::from(tm.yday);

    match c {
        b'a' => o.put(abbreviated(name(&WDAY_NAME, tm.wday))),
        b'A' => o.put(name(&WDAY_NAME, tm.wday)),
        b'b' | b'h' => o.put(abbreviated(name(&MON_NAME, tm.mon))),
        b'B' => o.put(name(&MON_NAME, tm.mon)),
        b'c' => format(o, b"%a %b %e %H:%M:%S %Y", tm),
        // Floor division: the century of year -1 is -1.
        b'C' => put_num(o, year.div_euclid(100), 2, b'0'),
        b'd' => put_num(o, i64::from(tm.mday), 2, b'0'),
        b'D' | b'x' => format(o, b"%m/%d/%y", tm),
        b'e' => put_num(o, i64::from(tm.mday), 2, b' '),
        b'F' => format(o, b"%Y-%m-%d", tm),
        b'g' => put_num(o, iso_week(tm).0.rem_euclid(100), 2, b'0'),
        b'G' => put_num(o, iso_week(tm).0, 1, b'0'),
        b'H' => put_num(o, i64::from(tm.hour), 2, b'0'),
        b'I' => {
            let hour = i64::from(tm.hour) % 12;
            put_num(o, if hour == 0 { 12 } else { hour }, 2, b'0');
        }
        b'j' => put_num(o, yday + 1, 3, b'0'),
        b'm' => put_num(o, i64::from(tm.mon) + 1, 2, b'0'),
        b'M' => put_num(o, i64::from(tm.min), 2, b'0'),
        b'n' => o.put(b"\n"),
        b'p' => o.put(if tm.hour < 12 { b"AM" } else { b"PM" }),
        b'r' => format(o, b"%I:%M:%S %p", tm),
        b'R' => format(o, b"%H:%M", tm),
        b's' => {
            // Seconds since the epoch of the local time in tm, as mktime computes
            // them; -1 if they cannot be represented.
            let mut copy = *tm;
            put_num(o, mktime(&mut copy).unwrap_or(-1), 1, b'0');
        }
        b'S' => put_num(o, i64::from(tm.sec), 2, b'0'),
        b't' => o.put(b"\t"),
        b'T' | b'X' => format(o, b"%H:%M:%S", tm),
        b'u' => put_num(o, if wday == 0 { 7 } else { wday }, 1, b'0'),
        b'U' => put_num(o, (yday + 7 - wday) / 7, 2, b'0'),
        b'V' => put_num(o, iso_week(tm).1, 2, b'0'),
        b'w' => put_num(o, wday, 1, b'0'),
        b'W' => put_num(o, (yday + 7 - (wday + 6).rem_euclid(7)) / 7, 2, b'0'),
        b'y' => put_num(o, year.rem_euclid(100), 2, b'0'),
        b'Y' => put_num(o, year, 1, b'0'),
        b'z' => {
            let minutes = tm.gmtoff.unsigned_abs() / 60;
            let hhmm = minutes / 60 * 100 + minutes % 60;
            o.put(if tm.gmtoff < 0 { b"-" } else { b"+" });
            // |gmtoff| / 36 is far below 2^63.
            put_num(o, hhmm as i64, 4, b'0');
        }
        b'Z' => o.put(tm.zone.as_bytes()),
        b'%' => o.put(b"%"),
        // Not a conversion: copy it as written.
        _ => o.put(&[b'%', c]),
    }
}

/// Conversions the E and O modifiers may precede (C17 7.27.3.5p4).
fn modifier_applies(modifier: u8, conversion: u8) -> bool {
    match modifier {
        b'E' => b"cCxXyY".contains(&conversion),
        b'O' => b"deHImMSuUVwWy".contains(&conversion),
        _ => false,
    }
}

fn format(o: &mut impl Sink, mut fmt: &[u8], tm: &Tm) {
    while !fmt.is_empty() && !o.full() {
        let literal = fmt.iter().position(|&b| b == b'%').unwrap_or(fmt.len());
        o.put(&fmt[..literal]);
        fmt = &fmt[literal..];
        match fmt {
            [] => break,
            // A lone '%' at the end is copied as written.
            [_] => {
                o.put(b"%");
                break;
            }
            [_, modifier, c, rest @ ..] if modifier_applies(*modifier, *c) => {
                conversion(o, *c, tm);
                fmt = rest;
            }
            [_, c, rest @ ..] => {
                conversion(o, *c, tm);
                fmt = rest;
            }
        }
    }
}

/// Formats `tm` according to `format` into `out` and returns the number of bytes
/// written, or `None` if the result does not fit (the contents of `out` are then
/// unspecified). No terminator is written, so a result of exactly `out.len()` bytes
/// fits, and an empty result is `Some(0)`.
///
/// `%s` converts `tm` with [`mktime`], and so follows `TZ`.
pub fn strftime(out: &mut [u8], format: &[u8], tm: &Tm) -> Option<usize> {
    let mut sink = SliceSink { out, len: 0, full: false };
    self::format(&mut sink, format, tm);
    (!sink.full).then_some(sink.len)
}

/// Formats `tm` according to `format`, appending to `out`.
pub fn strftime_append(out: &mut Vec<u8>, format: &[u8], tm: &Tm) {
    self::format(out, format, tm);
}
