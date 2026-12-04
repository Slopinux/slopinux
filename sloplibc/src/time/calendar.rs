//! Proleptic Gregorian calendar arithmetic and the UTC conversions [`gmtime`] and
//! [`timegm`] (C17 7.27.3, POSIX.1-2024), D-016.
//!
//! Dates are counted in 400-year eras of 146097 days, with years starting on 1 March
//! so that the leap day is the last day of the counting year; the day of the year is
//! then a fixed linear function of the month. All arithmetic is in `i64` with floor
//! division, so negative times work.

use core::fmt;

use crate::bytes::Lossy;
use crate::errno::{Errno, Result};

const SECS_PER_DAY: i64 = 86400;
const DAYS_PER_ERA: i64 = 146097;
/// Days from 0000-03-01 to 1970-01-01.
const EPOCH_SHIFT: i64 = 719468;

/// A time zone abbreviation ("UTC", "CEST", "+0330"), stored inline so that a [`Tm`]
/// is a plain value. Names longer than [`ZoneName::MAX`] bytes are cut to that length.
#[derive(Copy, Clone, PartialEq, Eq)]
pub struct ZoneName {
    len: u8,
    /// Bytes past `len` are always zero, which is what lets `==` be derived.
    bytes: [u8; ZoneName::MAX],
}

impl ZoneName {
    /// Longest abbreviation kept, in bytes.
    pub const MAX: usize = 32;

    /// No abbreviation: `%Z` prints nothing for it.
    pub const EMPTY: ZoneName = ZoneName { len: 0, bytes: [0; ZoneName::MAX] };

    pub const UTC: ZoneName = ZoneName::new(b"UTC");

    /// The first [`ZoneName::MAX`] bytes of `name`.
    pub const fn new(name: &[u8]) -> ZoneName {
        let mut zone = ZoneName::EMPTY;
        let mut i = 0;
        while i < name.len() && i < ZoneName::MAX {
            zone.bytes[i] = name[i];
            i += 1;
        }
        // i <= MAX = 32, so it fits.
        zone.len = i as u8;
        zone
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.bytes[..usize::from(self.len)]
    }

    pub fn len(&self) -> usize {
        usize::from(self.len)
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Appends one byte; false (and no change) when the name is already full.
    pub(super) fn push(&mut self, byte: u8) -> bool {
        let len = usize::from(self.len);
        if len >= ZoneName::MAX {
            return false;
        }
        self.bytes[len] = byte;
        self.len += 1;
        true
    }
}

impl Default for ZoneName {
    fn default() -> Self {
        ZoneName::EMPTY
    }
}

impl fmt::Display for ZoneName {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        Lossy(self.as_bytes()).fmt(f)
    }
}

impl fmt::Debug for ZoneName {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "\"{}\"", Lossy(self.as_bytes()))
    }
}

/// Broken-down time: the fields of C's `struct tm`, including the POSIX.1-2024
/// `tm_gmtoff` and `tm_zone`. `Tm::default()` is all zeros with an empty zone name.
#[derive(Copy, Clone, PartialEq, Eq, Debug, Default)]
pub struct Tm {
    /// Seconds, 0..=59 (no leap seconds).
    pub sec: i32,
    /// Minutes, 0..=59.
    pub min: i32,
    /// Hours, 0..=23.
    pub hour: i32,
    /// Day of the month, 1..=31.
    pub mday: i32,
    /// Months since January, 0..=11.
    pub mon: i32,
    /// Years since 1900.
    pub year: i32,
    /// Days since Sunday, 0..=6.
    pub wday: i32,
    /// Days since 1 January, 0..=365.
    pub yday: i32,
    /// Positive if daylight saving time is in effect, zero if not, negative if unknown.
    pub isdst: i32,
    /// Seconds east of UTC.
    pub gmtoff: i64,
    /// The zone abbreviation in effect.
    pub zone: ZoneName,
}

pub(super) fn is_leap(y: i64) -> bool {
    (y % 4 == 0 && y % 100 != 0) || y % 400 == 0
}

/// Days since 1970-01-01 of the proleptic Gregorian date y-m-d (m in 1..=12).
pub(super) fn days_from_civil(y: i64, m: i32, d: i32) -> i64 {
    // January and February belong to the previous counting year.
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400; // 0..=399
    let month = i64::from(if m > 2 { m - 3 } else { m + 9 });
    let doy = (153 * month + 2) / 5 + i64::from(d) - 1; // 0..=365, from 1 March
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; // 0..=146096
    era * DAYS_PER_ERA + doe - EPOCH_SHIFT
}

/// The inverse: year, month (1..=12) and day (1..=31) of a day number.
fn civil_from_days(z: i64) -> (i64, i32, i32) {
    let z = z + EPOCH_SHIFT;
    let era = z.div_euclid(DAYS_PER_ERA);
    let doe = z - era * DAYS_PER_ERA;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    // doy is 0..=365 and mp 0..=11, so day and month fit easily.
    let d = (doy - (153 * mp + 2) / 5 + 1) as i32;
    let m = (if mp < 10 { mp + 3 } else { mp - 9 }) as i32;
    let y = yoe + era * 400 + i64::from(m <= 2);
    (y, m, d)
}

/// The broken-down fields of `t + offset` seconds (`offset` east of UTC), with
/// `gmtoff = offset` and the given DST flag and zone name. Fails with `EOVERFLOW` if
/// the year does not fit in an `i32`.
pub(super) fn fill_tm(t: i64, offset: i64, isdst: bool, zone: ZoneName) -> Result<Tm> {
    // |t| goes up to 2^63: adding an offset of at most a day only fails at the
    // extremes.
    let local = t.checked_add(offset).ok_or(Errno::EOVERFLOW)?;
    let days = local.div_euclid(SECS_PER_DAY);
    let secs = local.rem_euclid(SECS_PER_DAY);
    let (y, m, d) = civil_from_days(days);
    let year = i32::try_from(y - 1900).map_err(|_| Errno::EOVERFLOW)?;

    Ok(Tm {
        // secs is 0..=86399, so the three clock fields fit.
        sec: (secs % 60) as i32,
        min: (secs / 60 % 60) as i32,
        hour: (secs / 3600) as i32,
        mday: d,
        mon: m - 1,
        year,
        wday: (days + 4).rem_euclid(7) as i32, // 1970-01-01 was a Thursday
        yday: (days - days_from_civil(y, 1, 1)) as i32,
        isdst: i32::from(isdst),
        gmtoff: offset,
        zone,
    })
}

/// Normalises `tm`'s fields (months beyond 11, negative days, ...) into seconds since
/// the epoch as if `tm` were UTC. The fields are `i32`, so every product and sum fits
/// in an `i64`.
pub(super) fn tm_to_seconds(tm: &Tm) -> i64 {
    let mon = i64::from(tm.mon);
    let y = i64::from(tm.year) + 1900 + mon.div_euclid(12);
    // rem_euclid(12) is 0..=11.
    let month = mon.rem_euclid(12) as i32 + 1;
    let days = days_from_civil(y, month, 1) + i64::from(tm.mday) - 1;
    days * SECS_PER_DAY
        + i64::from(tm.hour) * 3600
        + i64::from(tm.min) * 60
        + i64::from(tm.sec)
}

/// Broken-down UTC time of `t` seconds since the epoch; the zone name is "UTC". Fails
/// with `EOVERFLOW` if the year does not fit in an `i32`.
pub fn gmtime(t: i64) -> Result<Tm> {
    fill_tm(t, 0, false, ZoneName::UTC)
}

/// The inverse of [`gmtime`]: seconds since the epoch of `tm` read as UTC. Only
/// `sec`, `min`, `hour`, `mday`, `mon` and `year` are read; out-of-range values are
/// normalised (month 12 is January of the next year, day 0 the last day of the
/// previous month). On success `tm` is replaced by the normalised time, as `gmtime`
/// returns it. Fails with `EOVERFLOW`, leaving `tm` alone, if the resulting year does
/// not fit in an `i32`.
pub fn timegm(tm: &mut Tm) -> Result<i64> {
    let t = tm_to_seconds(tm);
    *tm = gmtime(t)?;
    Ok(t)
}
