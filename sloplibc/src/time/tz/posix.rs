//! POSIX TZ strings (POSIX XBD 8.3, with the RFC 8536 3.3.1 extensions), D-016:
//! `std offset [dst [offset] [,start[/time],end[/time]]]`.

use super::ZoneInfo;
use crate::time::calendar::{days_from_civil, fill_tm, is_leap, ZoneName};

/// The day a rule names.
#[derive(Copy, Clone)]
enum RuleDay {
    /// `Jn`: day 1..=365 of the year, never counting 29 February.
    Julian(i64),
    /// `n`: day 0..=365 of the year, counting 29 February.
    ZeroBased(i64),
    /// `Mm.w.d`: weekday `wday` (0 = Sunday) of week `week` (1..=5, 5 meaning the
    /// last) of month `month` (1..=12).
    Month { month: i32, week: i64, wday: i64 },
}

/// One end of the daylight saving period.
#[derive(Copy, Clone)]
struct RuleDate {
    day: RuleDay,
    /// Seconds after local midnight (may be negative or above 24 hours).
    time: i64,
}

/// The daylight saving half of a rule.
#[derive(Copy, Clone)]
pub(super) struct Dst {
    pub name: ZoneName,
    /// Seconds east of UTC.
    pub off: i64,
    start: RuleDate,
    end: RuleDate,
}

/// A parsed TZ string.
#[derive(Copy, Clone)]
pub(super) struct PosixTz {
    pub std: ZoneName,
    /// Seconds east of UTC.
    pub std_off: i64,
    pub dst: Option<Dst>,
}

/// Zone abbreviation: 3 or more letters, or `<...>` with letters, digits, '+' and '-'.
fn parse_name(s: &[u8]) -> Option<(ZoneName, &[u8])> {
    let quoted = s.first() == Some(&b'<');
    let mut rest = if quoted { &s[1..] } else { s };
    let mut name = ZoneName::EMPTY;

    while let Some((&c, tail)) = rest.split_first() {
        let allowed =
            c.is_ascii_alphabetic() || (quoted && (c.is_ascii_digit() || c == b'+' || c == b'-'));
        if !allowed {
            break;
        }
        if !name.push(c) {
            return None;
        }
        rest = tail;
    }
    if name.len() < 3 {
        return None;
    }
    if quoted {
        rest = rest.strip_prefix(b">")?;
    }
    Some((name, rest))
}

/// Decimal number of at most `max_digits` digits (3 at most here, so it cannot
/// overflow), not above `max`.
fn parse_number(s: &[u8], max_digits: usize, max: i64) -> Option<(i64, &[u8])> {
    let mut value = 0;
    let mut digits = 0;

    while digits < max_digits && digits < s.len() && s[digits].is_ascii_digit() {
        value = value * 10 + i64::from(s[digits] - b'0');
        digits += 1;
    }
    let rest = &s[digits..];
    if digits == 0 || rest.first().is_some_and(u8::is_ascii_digit) || value > max {
        return None;
    }
    Some((value, rest))
}

/// `[+|-]hh[:mm[:ss]]` in seconds; hours up to `max_hours`.
fn parse_hms(s: &[u8], max_hours: i64) -> Option<(i64, &[u8])> {
    let (sign, s) = match s.first() {
        Some(b'+') => (1, &s[1..]),
        Some(b'-') => (-1, &s[1..]),
        _ => (1, s),
    };
    let (hours, mut rest) = parse_number(s, 3, max_hours)?;
    let mut minutes = 0;
    let mut seconds = 0;

    if let Some(after) = rest.strip_prefix(b":") {
        (minutes, rest) = parse_number(after, 2, 59)?;
        if let Some(after) = rest.strip_prefix(b":") {
            (seconds, rest) = parse_number(after, 2, 59)?;
        }
    }
    Some((sign * (hours * 3600 + minutes * 60 + seconds), rest))
}

fn parse_date(s: &[u8]) -> Option<(RuleDate, &[u8])> {
    let (day, rest) = if let Some(after) = s.strip_prefix(b"J") {
        let (n, rest) = parse_number(after, 3, 365)?;
        if n < 1 {
            return None;
        }
        (RuleDay::Julian(n), rest)
    } else if let Some(after) = s.strip_prefix(b"M") {
        let (month, rest) = parse_number(after, 2, 12)?;
        if month < 1 {
            return None;
        }
        let (week, rest) = parse_number(rest.strip_prefix(b".")?, 1, 5)?;
        if week < 1 {
            return None;
        }
        let (wday, rest) = parse_number(rest.strip_prefix(b".")?, 1, 6)?;
        // month is 1..=12 here.
        (RuleDay::Month { month: month as i32, week, wday }, rest)
    } else {
        let (n, rest) = parse_number(s, 3, 365)?;
        (RuleDay::ZeroBased(n), rest)
    };

    match rest.strip_prefix(b"/") {
        // RFC 8536 allows -167..=167 hours here.
        Some(after) => {
            let (time, rest) = parse_hms(after, 167)?;
            Some((RuleDate { day, time }, rest))
        }
        None => Some((RuleDate { day, time: 7200 }, rest)), // default 02:00:00
    }
}

impl PosixTz {
    /// Parses a complete TZ string; `None` if it is not valid.
    pub(super) fn parse(s: &[u8]) -> Option<PosixTz> {
        let (std, rest) = parse_name(s)?;
        let (west, rest) = parse_hms(rest, 24)?;
        let std_off = -west; // POSIX offsets are west of UTC
        if rest.is_empty() {
            return Some(PosixTz { std, std_off, dst: None });
        }

        let (name, mut rest) = parse_name(rest)?;
        let mut off = std_off + 3600;
        if !rest.is_empty() && rest[0] != b',' {
            let west;
            (west, rest) = parse_hms(rest, 24)?;
            off = -west;
        }
        if rest.is_empty() {
            // No rule: the US rule since 2007, as other C libraries assume.
            rest = b",M3.2.0,M11.1.0";
        }
        let (start, rest) = parse_date(rest.strip_prefix(b",")?)?;
        let (end, rest) = parse_date(rest.strip_prefix(b",")?)?;
        if !rest.is_empty() {
            return None;
        }
        Some(PosixTz { std, std_off, dst: Some(Dst { name, off, start, end }) })
    }

    /// Offset, DST flag and abbreviation the rule gives for the instant `t` (UTC).
    pub(super) fn info(&self, t: i64) -> ZoneInfo {
        let standard = ZoneInfo { off: self.std_off, isdst: false, abbr: self.std };
        let Some(dst) = &self.dst else {
            return standard;
        };
        // A time whose year does not fit a `Tm` cannot be converted anyway; it is
        // reported as standard time.
        let Ok(tm) = fill_tm(t, self.std_off, false, ZoneName::EMPTY) else {
            return standard;
        };
        if dst.in_effect(self.std_off, t, i64::from(tm.year) + 1900) {
            ZoneInfo { off: dst.off, isdst: true, abbr: dst.name }
        } else {
            standard
        }
    }
}

impl RuleDate {
    /// Local wall-clock seconds (as if UTC) at which the date occurs in year `y`.
    fn local_seconds(&self, y: i64) -> i64 {
        const MONTH_DAYS: [i64; 12] = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
        let jan1 = days_from_civil(y, 1, 1);

        let day = match self.day {
            RuleDay::Julian(n) => jan1 + n - 1 + i64::from(is_leap(y) && n >= 60),
            RuleDay::ZeroBased(n) => jan1 + n,
            RuleDay::Month { month, week, wday } => {
                let first = days_from_civil(y, month, 1);
                let first_wday = (first + 4).rem_euclid(7);
                // The parser only produces months 1..=12.
                let length = MONTH_DAYS[(month - 1) as usize] + i64::from(month == 2 && is_leap(y));
                let mut mday = 1 + (wday - first_wday + 7) % 7 + 7 * (week - 1);
                if mday > length {
                    mday -= 7; // week 5 means the last such weekday
                }
                first + mday - 1
            }
        };
        day * 86400 + self.time
    }
}

impl Dst {
    /// Is daylight saving time in effect at `t` (UTC), an instant of year `y`?
    ///
    /// Each year k has one DST period: [start_k, end_k) when the end falls after the
    /// start, or [start_k, end_k+1) when it falls before (a southern-hemisphere rule,
    /// where DST spans the new year). `t` is in DST if it lies in any period that can
    /// reach it. Periods that overlap or touch simply merge, so an end that runs past
    /// the next year's start (rule times go up to 167 hours) cannot cut a later
    /// period short, and RFC 8536's "DST all year" (an end exactly at the next start)
    /// stays in DST. A period whose end equals its start is empty.
    fn in_effect(&self, std_off: i64, t: i64, y: i64) -> bool {
        // Rule times reach at most a week into a neighbouring year, so periods that
        // start in years y-2..=y+1 are the only ones that can contain t.
        (y - 2..=y + 1).any(|k| {
            // The start is in standard time, the end in daylight time.
            let start = self.start.local_seconds(k) - std_off;
            let mut end = self.end.local_seconds(k) - self.off;
            if end < start {
                end = self.end.local_seconds(k + 1) - self.off;
            }
            end > start && start <= t && t < end
        })
    }
}
