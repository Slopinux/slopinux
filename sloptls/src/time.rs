//! Certificate validity times (RFC 5280 section 4.1.2.5).
//!
//! The library never reads the clock: callers pass the current time as a
//! [`UnixTime`]. Certificate times are converted to the same scale.
//!
//! Accepted encodings, exactly as RFC 5280 profiles them:
//! - UTCTime `YYMMDDHHMMSSZ` (4.1.2.5.1) for the years 1950 to 2049: YY 50-99 means
//!   19YY and 00-49 means 20YY;
//! - GeneralizedTime `YYYYMMDDHHMMSSZ` (4.1.2.5.2) for any year from 0000 to 9999. RFC
//!   5280 tells CAs to use UTCTime before 2050; a GeneralizedTime before 2050 is still
//!   accepted (owners' answer to D-115 O-14, 2026-12-07: one Mozilla root has one).
//!
//! Seconds are required, the zone is `Z` only, there are no fractional seconds and no
//! offsets, and the date must exist in the proleptic Gregorian calendar (months 1-12,
//! the month's days with leap years, hours 0-23, minutes and seconds 0-59; no leap
//! second).

use crate::der::{tag, DerError, Tlv};

/// Seconds since 1970-01-01T00:00:00Z, ignoring leap seconds (the POSIX scale).
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct UnixTime(pub i64);

fn digits(bytes: &[u8]) -> Result<u32, DerError> {
    let mut value = 0u32;
    for &b in bytes {
        if !b.is_ascii_digit() {
            return Err(DerError::BadTime);
        }
        value = value * 10 + u32::from(b - b'0');
    }
    Ok(value)
}

fn is_leap(year: i64) -> bool {
    (year % 4 == 0 && year % 100 != 0) || year % 400 == 0
}

fn days_in_month(year: i64, month: u32) -> u32 {
    match month {
        4 | 6 | 9 | 11 => 30,
        2 if is_leap(year) => 29,
        2 => 28,
        _ => 31,
    }
}

/// Days from 1970-01-01 to the first day of `year` (year >= 0), counted from the
/// Gregorian leap rule: every 4th year, except centuries, except every 400th year.
fn days_before_year(year: i64) -> i64 {
    let y = year - 1;
    // Floor division, so that years before 1 AD (only 0000 here) count correctly.
    let leaps = |y: i64| y.div_euclid(4) - y.div_euclid(100) + y.div_euclid(400);
    365 * (year - 1970) + leaps(y) - leaps(1969)
}

/// Seconds since the epoch of a valid calendar date and time.
pub fn civil_to_unix(year: i64, month: u32, day: u32, hour: u32, minute: u32, second: u32) -> i64 {
    let mut days = days_before_year(year);
    for m in 1..month {
        days += i64::from(days_in_month(year, m));
    }
    days += i64::from(day) - 1;
    days * 86_400 + i64::from(hour) * 3600 + i64::from(minute) * 60 + i64::from(second)
}

fn parse_fields(year: i64, rest: &[u8]) -> Result<UnixTime, DerError> {
    // rest is MMDDHHMMSSZ.
    if rest.len() != 11 || rest[10] != b'Z' {
        return Err(DerError::BadTime);
    }
    let month = digits(&rest[0..2])?;
    let day = digits(&rest[2..4])?;
    let hour = digits(&rest[4..6])?;
    let minute = digits(&rest[6..8])?;
    let second = digits(&rest[8..10])?;
    if !(1..=12).contains(&month)
        || day < 1
        || day > days_in_month(year, month)
        || hour > 23
        || minute > 59
        || second > 59
    {
        return Err(DerError::BadTime);
    }
    Ok(UnixTime(civil_to_unix(year, month, day, hour, minute, second)))
}

/// Parses one `Time` value (UTCTime or GeneralizedTime) as RFC 5280 allows it.
pub fn parse_time(tlv: &Tlv<'_>) -> Result<UnixTime, DerError> {
    let c = tlv.content;
    match tlv.tag {
        tag::UTC_TIME => {
            if c.len() != 13 {
                return Err(DerError::BadTime);
            }
            let yy = i64::from(digits(&c[0..2])?);
            let year = if yy >= 50 { 1900 + yy } else { 2000 + yy };
            parse_fields(year, &c[2..])
        }
        tag::GENERALIZED_TIME => {
            if c.len() != 15 {
                return Err(DerError::BadTime);
            }
            let year = i64::from(digits(&c[0..4])?);
            parse_fields(year, &c[4..])
        }
        _ => Err(DerError::UnexpectedTag),
    }
}
