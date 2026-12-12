//! Calendar dates for repository publishing (Stage 8 #9 part 3, D-116): the one
//! date format the publisher commands accept and print, `YYYY-MM-DDTHH:MM:SSZ`
//! (RFC 3339 / ISO 8601 in UTC, seconds precision, the letter `Z` required),
//! converted to and from seconds since the Unix epoch, which is what repository
//! metadata stores (D-091). The proleptic Gregorian calendar; years 1970–9999.
//! Leap seconds do not exist in Unix time, so second 60 is refused.
use alloc::{format, string::String};

/// The largest year accepted (four digits).
pub const MAX_YEAR: u64 = 9999;
const DAY: u64 = 86_400;

fn leap(year: u64) -> bool {
    year.is_multiple_of(4) && (!year.is_multiple_of(100) || year.is_multiple_of(400))
}

fn month_days(year: u64, month: u64) -> u64 {
    match month {
        1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
        4 | 6 | 9 | 11 => 30,
        _ if leap(year) => 29,
        _ => 28,
    }
}

fn year_days(year: u64) -> u64 {
    if leap(year) {
        366
    } else {
        365
    }
}

/// The digits of `text` as a number, if `text` is exactly `width` ASCII digits.
fn digits(text: &[u8], width: usize) -> Option<u64> {
    if text.len() != width || !text.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(text.iter().fold(0u64, |n, d| n * 10 + u64::from(d - b'0')))
}

/// Parses `YYYY-MM-DDTHH:MM:SSZ` into seconds since the Unix epoch. Anything else
/// (lowercase `t`/`z`, offsets, fractions, missing fields, impossible days,
/// years before 1970) is `None`.
pub fn parse(text: &str) -> Option<u64> {
    let b = text.as_bytes();
    if b.len() != 20
        || b.get(4) != Some(&b'-')
        || b.get(7) != Some(&b'-')
        || b.get(10) != Some(&b'T')
        || b.get(13) != Some(&b':')
        || b.get(16) != Some(&b':')
        || b.get(19) != Some(&b'Z')
    {
        return None;
    }
    let year = digits(b.get(0..4)?, 4)?;
    let month = digits(b.get(5..7)?, 2)?;
    let day = digits(b.get(8..10)?, 2)?;
    let hour = digits(b.get(11..13)?, 2)?;
    let minute = digits(b.get(14..16)?, 2)?;
    let second = digits(b.get(17..19)?, 2)?;
    if !(1970..=MAX_YEAR).contains(&year)
        || !(1..=12).contains(&month)
        || day == 0
        || day > month_days(year, month)
        || hour > 23
        || minute > 59
        || second > 59
    {
        return None;
    }
    let mut days = (1970..year).map(year_days).sum::<u64>();
    days += (1..month).map(|m| month_days(year, m)).sum::<u64>();
    days += day - 1;
    Some(days * DAY + hour * 3600 + minute * 60 + second)
}

/// Formats seconds since the Unix epoch as `YYYY-MM-DDTHH:MM:SSZ`; times after
/// 9999-12-31T23:59:59Z (which `parse` never returns) are written as the number
/// of seconds followed by `s`, so output never fails.
pub fn format(seconds: u64) -> String {
    let mut days = seconds / DAY;
    let rest = seconds % DAY;
    let mut year = 1970;
    while year <= MAX_YEAR && days >= year_days(year) {
        days -= year_days(year);
        year += 1;
    }
    if year > MAX_YEAR {
        return format!("{}s", seconds);
    }
    let mut month = 1;
    while days >= month_days(year, month) {
        days -= month_days(year, month);
        month += 1;
    }
    format!(
        "{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z",
        year,
        month,
        days + 1,
        rest / 3600,
        rest % 3600 / 60,
        rest % 60
    )
}
