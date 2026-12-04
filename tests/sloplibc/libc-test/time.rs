//! Tests for the time module (Stage 2 #5, D-016): clocks and sleeping, the generated
//! tables in time_cases.rs (gmtime, strftime, the zone names and offsets, localtime
//! and mktime for POSIX TZ strings and TZif files), hostile TZif files, and a TZif
//! fuzz loop.
//!
//! TZif files are written to the current directory (a scratch directory under build/
//! on the host, the initramfs root in QEMU) and selected with TZDIR="." and
//! TZ=":<name>". POSIX TZ strings are tested with TZDIR pointing at a directory that
//! does not exist, so no file lookup can succeed.

// Generated data: kept as converted, not reformatted.
#[rustfmt::skip]
#[path = "time_cases.rs"]
mod cases;

use alloc::vec;
use alloc::vec::Vec;
use core::fmt::{self, Write as _};
use core::hint::black_box;

use sloplibc::bytes::Lossy;
use sloplibc::time::{
    clock, clock_gettime, daylight, difftime, gmtime, localtime, mktime, nanosleep, sleep,
    strftime, strftime_append, time, timegm, timezone, tzname, tzset, Timespec, Tm, ZoneName,
    CLOCK_MONOTONIC, CLOCK_REALTIME,
};
use sloplibc::{env, fd, fs, Errno};

use self::cases::{
    TmWant, TzZone, GMTIME_CASES, LOCAL_CASES, MKTIME_CASES, STRFTIME_CASES, TZ_FILES, TZ_ZONES,
};
use crate::harness::{expect, is_init};

/// A failure message formatted into a fixed buffer; what does not fit is cut at a
/// character boundary. (`alloc::format!` is not used: the toolchain's precompiled
/// `alloc` refers to the unwinder, which Slopinux programs do not link.)
struct Message {
    buf: [u8; 512],
    len: usize,
}

impl Message {
    fn new() -> Message {
        Message { buf: [0; 512], len: 0 }
    }

    fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("(message is not UTF-8)")
    }
}

impl fmt::Write for Message {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        for c in s.chars() {
            let mut encoded = [0u8; 4];
            let encoded = c.encode_utf8(&mut encoded).as_bytes();
            let Some(room) = self.buf.get_mut(self.len..self.len + encoded.len()) else {
                break;
            };
            room.copy_from_slice(encoded);
            self.len += encoded.len();
        }
        Ok(())
    }
}

/// Reports a failed check whose description is formatted.
fn fail_with(what: fmt::Arguments<'_>) {
    let mut message = Message::new();
    let _ = message.write_fmt(what);
    expect(false, message.as_str());
}

/// Failures of one table: only the first few are reported one by one.
struct Failures {
    count: usize,
    named_limit: usize,
}

impl Failures {
    fn new(named_limit: usize) -> Failures {
        Failures { count: 0, named_limit }
    }

    fn add(&mut self, what: fmt::Arguments<'_>) {
        if self.count < self.named_limit {
            fail_with(what);
        }
        self.count += 1;
    }
}

/// Compares every field; `zone` is the abbreviation wanted.
fn tm_equal(got: &Tm, w: &TmWant, zone: &[u8]) -> bool {
    got.sec == w.sec
        && got.min == w.min
        && got.hour == w.hour
        && got.mday == w.mday
        && got.mon == w.mon
        && got.year == w.year
        && got.wday == w.wday
        && got.yday == w.yday
        && got.isdst == w.isdst
        && got.gmtoff == w.gmtoff
        && got.zone.as_bytes() == zone
}

fn tm_from(w: &TmWant) -> Tm {
    Tm {
        sec: w.sec,
        min: w.min,
        hour: w.hour,
        mday: w.mday,
        mon: w.mon,
        year: w.year,
        wday: w.wday,
        yday: w.yday,
        isdst: w.isdst,
        gmtoff: w.gmtoff,
        zone: ZoneName::new(w.zone),
    }
}

fn write_file(name: &[u8], data: &[u8]) -> bool {
    let Ok(file) = fd::open(name, fd::O_WRONLY | fd::O_CREAT | fd::O_TRUNC | fd::O_CLOEXEC, 0o644)
    else {
        return false;
    };
    let written = fd::write(file, data) == Ok(data.len());
    fd::close(file).is_ok() && written
}

fn set_env(name: &[u8], value: &[u8]) {
    expect(env::set(name, value, true).is_ok(), "set an environment variable");
}

/// Selects the TZif file `name` in the current directory.
fn use_file(name: &[u8]) {
    let mut value = Vec::from(b":".as_slice());
    value.extend_from_slice(name);
    set_env(b"TZDIR", b".");
    set_env(b"TZ", &value);
    tzset();
}

/// Selects a POSIX TZ string (or whatever `value` is) with no zone file in reach.
fn use_posix(value: &[u8]) {
    set_env(b"TZDIR", b"./slop-no-zoneinfo");
    set_env(b"TZ", value);
    tzset();
}

fn select_zone(z: &TzZone) {
    if z.is_file {
        use_file(z.value);
    } else {
        use_posix(z.value);
    }
}

fn test_clocks() {
    let now = clock_gettime(CLOCK_REALTIME);
    expect(matches!(now, Ok(ts) if ts.tv_sec > 1_600_000_000), "CLOCK_REALTIME is after 2020");
    let now = now.unwrap_or_default();
    expect((0..1_000_000_000).contains(&now.tv_nsec), "tv_nsec is in range");
    let t1 = time();
    let t2 = time();
    expect(
        matches!((t1, t2), (Ok(t1), Ok(t2)) if t2 >= t1 && t1 >= now.tv_sec),
        "time() agrees with the clock",
    );

    let a = clock_gettime(CLOCK_MONOTONIC);
    expect(a.is_ok(), "CLOCK_MONOTONIC");
    // 20 ms
    expect(nanosleep(&Timespec { tv_sec: 0, tv_nsec: 20_000_000 }).is_ok(), "nanosleep 20 ms");
    let b = clock_gettime(CLOCK_MONOTONIC);
    expect(b.is_ok(), "CLOCK_MONOTONIC again");
    let (a, b) = (a.unwrap_or_default(), b.unwrap_or_default());
    let elapsed = (b.tv_sec - a.tv_sec) * 1_000_000_000 + (b.tv_nsec - a.tv_nsec);
    expect(elapsed >= 20_000_000, "nanosleep sleeps at least the requested time");
    expect(sleep(0) == 0, "sleep(0) returns 0");

    let c1 = clock();
    let mut spin = 0u64;
    while black_box(spin) < 30_000_000 {
        spin += 1;
    }
    let c2 = clock();
    expect(
        matches!((c1, c2), (Some(c1), Some(c2)) if c1 >= 0 && c2 > c1),
        "clock() advances with CPU work",
    );

    expect(
        matches!(
            nanosleep(&Timespec { tv_sec: 0, tv_nsec: 1_000_000_000 }),
            Err((Errno::EINVAL, _))
        ),
        "nanosleep with tv_nsec = 10^9 fails with EINVAL",
    );
    expect(
        matches!(nanosleep(&Timespec { tv_sec: -1, tv_nsec: 0 }), Err((Errno::EINVAL, _))),
        "nanosleep with a negative time fails with EINVAL",
    );
    expect(
        clock_gettime(12345) == Err(Errno::EINVAL),
        "clock_gettime of an unknown clock fails with EINVAL",
    );

    expect(difftime(10, 3) == 7.0 && difftime(3, 10) == -7.0, "difftime");
    expect(
        difftime(i64::MAX, -1) == 9223372036854775808.0,
        "difftime past i64::MAX is computed in f64",
    );
    expect(difftime(1 << 53, -(1 << 53)) == 18014398509481984.0, "difftime of 2^54");
}

fn test_gmtime() {
    let mut failures = Failures::new(12);

    for c in GMTIME_CASES {
        let result = gmtime(c.t);
        if !c.ok {
            if result != Err(Errno::EOVERFLOW) {
                failures.add(format_args!("gmtime({}) must fail with EOVERFLOW", c.t));
            }
            continue;
        }
        // glibc says "GMT"; Slopinux says "UTC" (D-016).
        let tm = match result {
            Ok(tm) if tm_equal(&tm, &c.want, b"UTC") => tm,
            _ => {
                failures.add(format_args!("gmtime({}) fields", c.t));
                continue;
            }
        };
        // timegm inverts it.
        let mut copy = tm;
        if timegm(&mut copy) != Ok(c.t) || !tm_equal(&copy, &c.want, b"UTC") {
            failures.add(format_args!("timegm of gmtime({})", c.t));
        }
    }
    expect(failures.count == 0, "every gmtime case matches");
    expect(matches!(gmtime(0), Ok(tm) if tm.year == 70), "gmtime(0) is 1970");

    // A time that cannot be represented leaves the caller's Tm alone.
    let mut far = Tm { year: i32::MAX, mon: 12, mday: 1, ..Tm::default() };
    let before = far;
    expect(
        timegm(&mut far) == Err(Errno::EOVERFLOW) && far == before,
        "timegm past the last year fails with EOVERFLOW and keeps its argument",
    );
    // Out-of-range fields are normalised.
    let mut loose = Tm { year: 100, mon: 14, mday: 0, hour: 25, min: -1, sec: 60, ..Tm::default() };
    expect(
        timegm(&mut loose) == Ok(983408400)
            && (loose.year, loose.mon, loose.mday) == (101, 2, 1)
            && (loose.hour, loose.min, loose.sec) == (1, 0, 0)
            && (loose.wday, loose.yday) == (4, 59),
        "timegm normalises out-of-range fields",
    );
}

fn test_strftime() {
    const FORMAT: &[u8] = concat!(
        "%a|%A|%b|%B|%c|%C|%d|%D|%e|%F|%g|%G|%h|%H|%I|%j|%m|%M|%n|%p|%r|%R|%S|%t|%T|",
        "%u|%U|%V|%w|%W|%x|%X|%y|%Y|%z|%Z|%%|%Ec|%EC|%Ex|%EX|%Ey|%EY|%Od|%Oe|%OH|%OI|",
        "%Om|%OM|%OS|%Ou|%OU|%OV|%Ow|%OW|%Oy|%q|%Ed|%s"
    )
    .as_bytes();
    let mut failures = Failures::new(4);
    let mut buf = [0u8; 1024];
    let mut appended = Vec::new();
    let mut append_differs = 0;

    use_posix(b"UTC0"); // %s uses mktime
    for c in STRFTIME_CASES {
        let tm = tm_from(&c.tm);
        let got = strftime(&mut buf, FORMAT, &tm).map(|len| &buf[..len]);
        if got != Some(c.want) {
            // Both texts, each cut to 200 bytes.
            let shown = got.unwrap_or(b"(does not fit)");
            let shown = &shown[..shown.len().min(200)];
            let want = &c.want[..c.want.len().min(200)];
            if failures.count < 4 {
                fail_with(format_args!("strftime at {}: got [{}]", c.t, Lossy(shown)));
                fail_with(format_args!("                   want [{}]", Lossy(want)));
            }
            failures.count += 1;
        }
        appended.clear();
        appended.extend_from_slice(b"kept:");
        strftime_append(&mut appended, FORMAT, &tm);
        if appended.strip_prefix(b"kept:".as_slice()) != Some(c.want) {
            append_differs += 1;
        }
    }
    expect(failures.count == 0, "every strftime case matches");
    expect(append_differs == 0, "strftime_append gives the same text after what was there");

    // Too small a buffer: None; exactly enough room works (no terminator is written).
    let mut tm = Tm { year: 124, mday: 2, ..Tm::default() };
    expect(
        strftime(&mut buf[..9], b"%Y-%m-%d", &tm).is_none(),
        "strftime into a short buffer is None",
    );
    expect(
        strftime(&mut buf[..10], b"%Y-%m-%d", &tm) == Some(10) && &buf[..10] == b"2024-01-02",
        "strftime into an exact buffer",
    );
    expect(strftime(&mut [], b"x", &tm).is_none(), "strftime into an empty buffer");
    expect(strftime(&mut buf, b"", &tm) == Some(0), "strftime of an empty format");
    expect(
        strftime(&mut [], b"", &tm) == Some(0),
        "strftime of an empty format into an empty buffer",
    );
    // A conversion that does not fit after literal text that does.
    expect(strftime(&mut buf[..5], b"ab%Y", &tm).is_none(), "strftime: a number that does not fit");
    expect(
        strftime(&mut buf[..6], b"ab%Y", &tm) == Some(6) && &buf[..6] == b"ab2024",
        "strftime: literal text and a number that just fit",
    );
    // A '%' at the very end, and modifiers on conversions that do not take them.
    expect(
        strftime(&mut buf, b"100%", &tm) == Some(4) && &buf[..4] == b"100%",
        "strftime copies a trailing %",
    );
    expect(
        strftime(&mut buf, b"%Ea|%Oc|%E", &tm) == Some(10) && &buf[..10] == b"%Ea|%Oc|%E",
        "strftime copies misplaced E and O modifiers",
    );
    // No zone name: %Z prints nothing.
    expect(
        strftime(&mut buf, b"[%Z]", &tm) == Some(2) && &buf[..2] == b"[]",
        "strftime %Z with an empty zone name",
    );
    // Out-of-range names never index outside the tables.
    tm.wday = 9;
    tm.mon = -3;
    expect(
        strftime(&mut buf, b"%a %A %b %B", &tm) == Some(7) && &buf[..7] == b"? ? ? ?",
        "strftime prints ? for out-of-range names",
    );
    // Offsets that are not whole hours, and extreme field values.
    let odd = Tm { gmtoff: -(3 * 3600 + 30 * 60 + 59), ..Tm::default() };
    expect(
        strftime(&mut buf, b"%z", &odd) == Some(5) && &buf[..5] == b"-0330",
        "strftime %z drops the seconds of the offset",
    );
    let extreme = Tm {
        sec: i32::MIN,
        min: i32::MAX,
        hour: i32::MIN,
        mday: i32::MAX,
        mon: i32::MAX,
        year: i32::MIN,
        wday: i32::MIN,
        yday: i32::MAX,
        isdst: -1,
        gmtoff: i64::MIN,
        zone: ZoneName::EMPTY,
    };
    expect(
        strftime(&mut buf, FORMAT, &extreme).is_some(),
        "strftime of extreme field values does not overflow",
    );
}

fn test_zones() {
    for file in TZ_FILES {
        expect(write_file(file.name, file.data), "write a test TZif file");
    }

    let mut failures = Failures::new(12);
    for (i, z) in TZ_ZONES.iter().enumerate() {
        select_zone(z);
        let names = tzname();
        if names[0].as_bytes() != z.tzname0
            || names[1].as_bytes() != z.tzname1
            || timezone() != z.timezone
            || daylight() != z.daylight
        {
            failures.add(format_args!(
                "tzname/timezone/daylight of zone {i} (timezone {})",
                timezone()
            ));
        }
    }
    expect(failures.count == 0, "tzname, timezone and daylight match for every zone");

    let mut failures = Failures::new(12);
    let mut selected = None;
    for c in LOCAL_CASES {
        if selected != Some(c.zone) {
            select_zone(&TZ_ZONES[c.zone]);
            selected = Some(c.zone);
        }
        if !matches!(localtime(c.t), Ok(tm) if tm_equal(&tm, &c.want, c.want.zone)) {
            failures.add(format_args!("localtime in zone {} at {}", c.zone, c.t));
        }
    }
    expect(failures.count == 0, "every localtime case matches");

    let mut failures = Failures::new(12);
    let mut selected = None;
    for (i, c) in MKTIME_CASES.iter().enumerate() {
        if selected != Some(c.zone) {
            select_zone(&TZ_ZONES[c.zone]);
            selected = Some(c.zone);
        }
        let mut tm = Tm {
            sec: c.sec,
            min: c.min,
            hour: c.hour,
            mday: c.mday,
            mon: c.mon,
            year: c.year,
            isdst: c.isdst,
            ..Tm::default()
        };
        if mktime(&mut tm) != Ok(c.want_t) || !tm_equal(&tm, &c.want, c.want.zone) {
            failures.add(format_args!("mktime case {i} (zone {})", c.zone));
        }
    }
    expect(failures.count == 0, "every mktime case matches");
}

/// Local time of `t` in the current TZ; checks offset, DST flag and abbreviation.
fn zone_is(t: i64, off: i64, isdst: i32, abbr: &[u8]) -> bool {
    matches!(localtime(t), Ok(tm) if tm.gmtoff == off && tm.isdst == isdst && tm.zone.as_bytes() == abbr)
}

/// tzname, timezone and daylight of the current zone.
fn globals_are(std: &[u8], dst: &[u8], west: i64, has_dst: bool) -> bool {
    let names = tzname();
    names[0].as_bytes() == std
        && names[1].as_bytes() == dst
        && timezone() == west
        && daylight() == has_dst
}

/// RFC 8536 behaviour where glibc differs (D-016).
fn test_rfc8536() {
    // "DST all year" (RFC 8536 3.3.1), as a footer and as a TZ string: daylight
    // time at every instant, including the last hours of the year.
    use_file(b"slop-tz-allyear");
    expect(
        zone_is(1672531200, -14400, 1, b"EDT")
            && zone_is(1672549199, -14400, 1, b"EDT")
            && zone_is(1688169600, -14400, 1, b"EDT"),
        "all-year DST footer: always EDT",
    );
    expect(globals_are(b"EST", b"EDT", 18000, true), "all-year DST footer: globals");
    use_posix(b"EST5EDT,0/0,J365/25");
    expect(
        zone_is(0, -14400, 1, b"EDT")
            && zone_is(1672531200, -14400, 1, b"EDT")
            && zone_is(1704067199, -14400, 1, b"EDT"),
        "all-year DST string: always EDT",
    );

    // No transitions: the footer rule applies to every time (RFC 8536 3.2).
    use_file(b"slop-tz-notrans");
    expect(
        zone_is(1808620775, 0, 1, b"+00") && zone_is(1704067200, -3600, 0, b"-01"),
        "footer without transitions applies",
    );
    expect(globals_are(b"-01", b"+00", 3600, true), "footer without transitions: globals");

    // Before the first transition, time type 0 applies (here a DST type).
    use_file(b"slop-tz-type0dst");
    expect(
        zone_is(0, 7200, 1, b"XDT") && zone_is(1700000000, 3600, 0, b"XST"),
        "time type 0 before the first transition",
    );
    expect(
        tzname()[0].as_bytes() == b"XST" && timezone() == -3600 && daylight(),
        "type-0 DST zone: globals (daylight: DST was used)",
    );
}

/// POSIX rules as DST periods (D-016, PR #10 review). Expected values are glibc's,
/// except where noted.
fn test_rule_periods() {
    // A period whose end (Dec 31 + 26 h, + 48 h, day 365 + 25 h) runs past the next
    // year's start must not cut that year's period short: before the fix these were
    // reported as standard time for most of the year.
    use_posix(b"EST5EDT,0/0,J365/26");
    expect(zone_is(1720000000, -14400, 1, b"EDT"), "J365/26: July is EDT");
    use_posix(b"EST5EDT,0/0,J365/48");
    expect(zone_is(1736000000, -14400, 1, b"EDT"), "J365/48: January is EDT");
    use_posix(b"AAA-14:45BBB,0/0,365/25");
    expect(zone_is(1720000000, 56700, 1, b"BBB"), "365/25 with a +14:45 zone: July is BBB");

    // Across the new year the periods overlap, so DST continues. glibc evaluates each
    // UTC year on its own and reports a few hours of EST here.
    use_posix(b"EST5EDT,0/0,J365/26");
    expect(zone_is(1735696800, -14400, 1, b"EDT"), "J365/26: DST continues over 1 January");

    // A southern period crossing the new year (Dec 31 23:00 to Jan 1 + 50 h).
    use_posix(b"AAA-10BBB,J365/23,J1/50");
    expect(
        zone_is(1704024000, 36000, 0, b"AAA")
            && zone_is(1704027600, 39600, 1, b"BBB")
            && zone_is(1704204000, 39600, 1, b"BBB")
            && zone_is(1704207600, 36000, 0, b"AAA"),
        "southern period over the new year: both edges",
    );

    // Periods reach into neighbouring years: one starting 48 hours before 1 January
    // already covers 31 December (glibc only consults that year's own rule and says
    // standard time), and a period from 6 January to 4 January of the next year
    // covers 2 January two calendar years after the year it began in.
    use_posix(b"AAA-10BBB,J1/-48,J100");
    expect(zone_is(1735596000, 39600, 1, b"BBB"), "a period starting before 1 January");
    use_posix(b"AAA-10BBB,J365/150,J365/100");
    expect(zone_is(1735743600, 39600, 1, b"BBB"), "a period that began two years earlier");

    // A rule whose start and end swap order between years: in 2016 the end (Aug 22
    // 02:00) precedes the start (Aug 22 23:00), so DST runs until the end in August
    // 2017. glibc judges 2017 on its own and says standard time.
    use_posix(b"AAA1:45BBB,235/-1,M8.4.1");
    expect(zone_is(1497688915, -2700, 1, b"BBB"), "order-swapping rule: DST until the next end");
}

/// mktime of a local date and time; `None` if it fails.
fn mk(y: i32, mon: i32, d: i32, h: i32, mi: i32, isdst: i32) -> Option<(i64, Tm)> {
    let mut tm =
        Tm { year: y - 1900, mon: mon - 1, mday: d, hour: h, min: mi, isdst, ..Tm::default() };
    let t = mktime(&mut tm).ok()?;
    Some((t, tm))
}

/// Repeated and skipped wall-clock times without a DST hint (D-016): the earliest
/// instant, and after a gap.
fn test_mktime_unclear() {
    use_posix(b"CET-1CEST,M3.5.0,M10.5.0/3");
    expect(
        matches!(mk(2022, 10, 30, 2, 30, -1), Some((1667089800, tm)) if tm.isdst == 1),
        "repeated 02:30 in autumn: the earlier, CEST instant",
    );
    expect(
        matches!(mk(2022, 10, 30, 2, 30, 0), Some((1667093400, tm)) if tm.isdst == 0),
        "repeated 02:30 with isdst 0: the CET instant",
    );
    expect(
        matches!(mk(2022, 3, 27, 2, 30, -1), Some((1648344600, tm))
            if tm.hour == 3 && tm.min == 30 && tm.isdst == 1),
        "skipped 02:30 in spring lands at 03:30 CEST",
    );
    use_posix(b"AEST-10AEDT,M10.1.0,M4.1.0/3");
    expect(
        matches!(mk(2022, 4, 3, 2, 30, -1), Some((1648913400, tm)) if tm.isdst == 1),
        "southern repeated hour: the earlier, AEDT instant",
    );
    use_posix(b"IST-1GMT0,M10.5.0,M3.5.0/1");
    expect(
        matches!(mk(2022, 3, 27, 1, 0, -1), Some((1648342800, tm)) if tm.hour == 2),
        "negative-DST zone: a skipped hour lands after the gap",
    );
    // No DST in the zone, DST requested: the conventional hour ahead.
    use_posix(b"UTC0");
    expect(
        matches!(mk(2024, 6, 1, 12, 0, 1), Some((1717239600, tm)) if tm.hour == 11 && tm.isdst == 0),
        "isdst 1 in a zone without DST presumes an hour ahead",
    );

    // A time that cannot be represented leaves the caller's Tm alone.
    let mut far = Tm { year: i32::MAX, mon: 12, mday: 1, isdst: -1, ..Tm::default() };
    let before = far;
    expect(
        mktime(&mut far) == Err(Errno::EOVERFLOW) && far == before,
        "mktime past the last year fails with EOVERFLOW and keeps its argument",
    );
    expect(localtime(i64::MAX) == Err(Errno::EOVERFLOW), "localtime(i64::MAX) is EOVERFLOW");
    use_posix(b"CET-1CEST,M3.5.0,M10.5.0/3");
    expect(
        localtime(i64::MAX) == Err(Errno::EOVERFLOW)
            && localtime(i64::MIN) == Err(Errno::EOVERFLOW),
        "localtime at the ends of i64 is EOVERFLOW in a zone with a rule",
    );
}

/// `prefix` followed by a relative path of `len - prefix.len()` bytes in total that
/// names slop-tz-warsawish in the current directory: "./" repeated (and one ".//"
/// when the count is odd) before the name.
fn padded_zone_path(prefix: &[u8], len: usize) -> Vec<u8> {
    const NAME: &[u8] = b"slop-tz-warsawish";
    let mut path = prefix.to_vec();
    let padding = len - prefix.len() - NAME.len();
    if padding % 2 == 1 {
        path.extend_from_slice(b".//");
    }
    while path.len() < len - NAME.len() {
        path.extend_from_slice(b"./");
    }
    path.extend_from_slice(NAME);
    path
}

fn test_tz_selection() {
    const INVALID: [&[u8]; 11] = [
        b"garbage",
        b"AB1",
        b"EST",
        b"EST5EDT,M3",
        b"EST25",
        b"EST5EDT,M13.1.0,M11.1.0",
        b"<AB>5",
        b"EST5EDT,J0,J5",
        b":slop-tz-missing",
        b":../etc/x",
        b"",
    ];
    let t = 1700000000;

    for value in INVALID {
        use_posix(value);
        expect(
            zone_is(t, 0, 0, b"UTC") && globals_are(b"UTC", b"UTC", 0, false),
            "an invalid TZ falls back to UTC",
        );
    }
    use_posix(&[b'A'; 1999]);
    expect(zone_is(t, 0, 0, b"UTC"), "a 1999-byte TZ falls back to UTC");

    // Zone names in a TZ string: 32 letters at most.
    let mut value = vec![b'A'; 32];
    value.extend_from_slice(b"-1");
    use_posix(&value);
    expect(
        zone_is(t, 3600, 0, &[b'A'; 32]) && globals_are(&[b'A'; 32], &[b'A'; 32], -3600, false),
        "a 32-letter zone name",
    );
    value.insert(0, b'A');
    use_posix(&value);
    expect(zone_is(t, 0, 0, b"UTC"), "a 33-letter zone name is refused");

    // Zone file names: a path below 1024 bytes in TZDIR, a TZ value below 1024 bytes
    // (test_zones wrote slop-tz-warsawish).
    use_file(&padded_zone_path(b"", 1021));
    expect(zone_is(t, 3600, 0, b"CET"), "a 1021-byte name in TZDIR \".\" loads");
    use_file(&padded_zone_path(b"", 1022));
    expect(zone_is(t, 0, 0, b"UTC"), "a 1024-byte path is refused");
    let mut cwd = [0u8; 512];
    match fs::getcwd(&mut cwd) {
        Ok(dir) => {
            let mut prefix = dir.to_vec();
            if prefix.last() != Some(&b'/') {
                prefix.push(b'/');
            }
            // ":" and the path: 1023 bytes are used, 1024 are not.
            use_file(&padded_zone_path(&prefix, 1022));
            expect(zone_is(t, 3600, 0, b"CET"), "a 1023-byte TZ value loads");
            use_file(&padded_zone_path(&prefix, 1023));
            expect(zone_is(t, 0, 0, b"UTC"), "a 1024-byte TZ value is refused");
        }
        Err(_) => expect(false, "getcwd for the TZ length test"),
    }

    // A changed TZ is picked up without an explicit tzset.
    set_env(b"TZ", b"XXX-14");
    expect(matches!(localtime(t), Ok(tm) if tm.gmtoff == 50400), "TZ change seen (1)");
    set_env(b"TZ", b"YYY+12");
    expect(matches!(localtime(t), Ok(tm) if tm.gmtoff == -43200), "TZ change seen (2)");
    expect(
        matches!(localtime(t), Ok(tm) if tm.gmtoff == -43200 && tm.zone.as_bytes() == b"YYY"),
        "localtime again with TZ unchanged",
    );
    let mut tm = Tm { year: 123, mon: 10, mday: 14, hour: 10, min: 13, sec: 20, ..Tm::default() };
    set_env(b"TZ", b"XXX-14");
    // The local time of t in YYY+12, read in XXX-14.
    expect(mktime(&mut tm) == Ok(t - 43200 - 50400), "TZ change seen by mktime");

    // TZ unset: /etc/localtime, else UTC (the image has no /etc/localtime yet).
    expect(env::unset(b"TZ").is_ok(), "unset TZ");
    tzset();
    if is_init() {
        expect(zone_is(t, 0, 0, b"UTC"), "TZ unset without /etc/localtime is UTC");
    } else if let Ok(file) = fd::open(b"/etc/localtime", fd::O_RDONLY, 0) {
        let _ = fd::close(file);
        let a = localtime(t);
        expect(a.is_ok(), "localtime with TZ unset");
        set_env(b"TZ", b":/etc/localtime");
        let b = localtime(t);
        expect(
            matches!((a, b), (Ok(a), Ok(b)) if a.gmtoff == b.gmtoff && a.zone == b.zone),
            "TZ unset reads /etc/localtime",
        );
    }

    // A relative zone name may not leave TZDIR, even when the file exists: the copy
    // one directory up (still under build/ on the host, / in QEMU) is refused.
    expect(
        write_file(b"../slop-tz-dotdot", TZ_FILES[0].data),
        "write a zone file in the parent directory",
    );
    use_file(b"../slop-tz-dotdot");
    expect(zone_is(t, 0, 0, b"UTC"), "a relative name with .. is refused");
    use_file(b"./slop-tz-warsawish");
    expect(zone_is(t, 3600, 0, b"CET"), "a relative name without .. loads");
    expect(fs::unlink(b"../slop-tz-dotdot").is_ok(), "remove the parent-directory zone file");

    // An explicit tzset re-reads a replaced file; without one the old zone stays.
    expect(write_file(b"slop-tz-swap", TZ_FILES[0].data), "write a zone file to replace");
    use_file(b"slop-tz-swap");
    expect(zone_is(t, 3600, 0, b"CET"), "the zone file before it is replaced");
    expect(write_file(b"slop-tz-swap", TZ_FILES[1].data), "replace the zone file");
    expect(zone_is(t, 3600, 0, b"CET"), "a replaced zone file is not re-read implicitly");
    tzset();
    expect(zone_is(t, 39600, 1, b"AEDT"), "tzset re-reads a replaced zone file");

    use_posix(b"UTC0");
    let mut buf = [0u8; 16];
    let mut tm = Tm { year: 1 - 1900, ..Tm::default() };
    expect(
        strftime(&mut buf, b"%C|%Y", &tm) == Some(4) && &buf[..4] == b"00|1",
        "%C of year 1 is 00 (C17: two digits)",
    );
    tm.year = 999 - 1900;
    expect(strftime(&mut buf, b"%C", &tm) == Some(2) && &buf[..2] == b"09", "%C of year 999 is 09");
}

/// Offsets inside a TZif image: the parts of the version-2+ data block.
struct Layout {
    /// Start of the second header.
    v2: usize,
    times: usize,
    idx: usize,
    types: usize,
    chars: usize,
    /// Standard/wall indicators, then UT/local indicators (one byte per type each).
    isstd: usize,
    footer: usize,
    typecnt: usize,
    charcnt: usize,
}

fn rd32(d: &[u8], at: usize) -> usize {
    u32::from_be_bytes([d[at], d[at + 1], d[at + 2], d[at + 3]]) as usize
}

/// The layout of a file that has both indicator arrays, as the table's files do.
fn layout(d: &[u8]) -> Layout {
    let (tc, ty, ch) = (rd32(d, 32), rd32(d, 36), rd32(d, 40));
    let v1 = tc * 5 + ty * 6 + ch + rd32(d, 28) * 8 + rd32(d, 20) + rd32(d, 24);
    let v2 = 44 + v1;
    let timecnt = rd32(d, v2 + 32);
    let typecnt = rd32(d, v2 + 36);
    let charcnt = rd32(d, v2 + 40);
    let times = v2 + 44;
    let idx = times + timecnt * 8;
    let types = idx + timecnt;
    let chars = types + typecnt * 6;
    let isstd = chars + charcnt;
    Layout { v2, times, idx, types, chars, isstd, footer: isstd + 2 * typecnt, typecnt, charcnt }
}

/// Writes the image and checks that the zone falls back to UTC.
fn expect_rejected(image: &[u8], what: &str) {
    expect(write_file(b"slop-tz-bad", image), "write a corrupted TZif file");
    use_file(b"slop-tz-bad");
    expect(zone_is(1700000000, 0, 0, b"UTC") && tzname()[0].as_bytes() == b"UTC", what);
}

fn test_hostile_files() {
    let base = TZ_FILES[0].data; // slop-tz-warsawish, version 2
    let len = base.len();
    let l = layout(base);

    expect(base[4] == b'2', "the base TZif file is version 2");
    expect(
        l.footer < len && base[l.footer] == b'\n' && base[len - 1] == b'\n',
        "the base TZif file has its footer where the layout says",
    );
    expect(write_file(b"slop-tz-bad", base), "write the intact copy");
    use_file(b"slop-tz-bad");
    expect(zone_is(1700000000, 3600, 0, b"CET"), "the intact copy loads");

    // Each case starts from a fresh copy with one spare byte after the file.
    let corrupt = |used: usize, edit: &dyn Fn(&mut [u8]), what: &str| {
        let mut image = base.to_vec();
        image.push(0);
        edit(&mut image);
        expect_rejected(&image[..used], what);
    };

    corrupt(len, &|image| image[0] = b'X', "bad magic is rejected");
    corrupt(len, &|image| image[4] = b'5', "unknown version is rejected");
    corrupt(len - 1, &|_| (), "a truncated file is rejected");
    corrupt(len + 1, &|image| image[len] = b'x', "trailing bytes are rejected");
    corrupt(40, &|_| (), "a short header is rejected");
    corrupt(len, &|image| image[l.v2 + 31] = 1, "leap-second records are rejected");
    corrupt(len, &|image| image[l.v2 + 35] = 0xff, "an oversized timecnt is rejected");
    corrupt(len, &|image| image[l.v2 + 36] = 1, "typecnt above 256 is rejected");
    corrupt(
        len,
        &|image| image.copy_within(l.times..l.times + 8, l.times + 8),
        "unsorted transition times are rejected",
    );
    corrupt(len, &|image| image[l.idx] = l.typecnt as u8, "a type index out of range is rejected");
    corrupt(
        len,
        &|image| image[l.types + 5] = l.charcnt as u8,
        "an abbreviation index out of range is rejected",
    );
    corrupt(len, &|image| image[l.types + 4] = 2, "an isdst value of 2 is rejected");
    corrupt(len, &|image| image[l.types] = 0x7f, "an offset beyond 26 hours is rejected");
    corrupt(
        len,
        &|image| image[l.chars + l.charcnt - 1] = b'Z',
        "an unterminated abbreviation is rejected",
    );
    corrupt(len, &|image| image[l.isstd] = 2, "an isstd value of 2 is rejected");
    corrupt(len, &|image| image[l.isstd + l.typecnt] = 2, "an isut value of 2 is rejected");
    corrupt(len, &|image| image[l.footer] = 2, "a footer without its first newline is rejected");
    corrupt(len, &|image| image[len - 1] = b'x', "a footer without its newline is rejected");
    corrupt(len, &|image| image[len - 2] = b'!', "an invalid footer TZ string is rejected");
    // A NUL after "CET-1CEST" would leave a valid, shorter TZ string.
    corrupt(len, &|image| image[l.footer + 1 + 9] = 0, "a NUL inside the footer is rejected");
    corrupt(len, &|image| image[l.v2 + 4] = b'3', "mismatched header versions are rejected");
}

/// Writes a minimal version-2 TZif file with `n` transitions alternating between AAA
/// (+1h) and BBB (+2h, DST), 1000 s apart from t = 10^6. Built here rather than
/// stored because the data is large and regular.
fn write_many_transitions(name: &[u8], n: u32) -> bool {
    const TYPES: [u8; 12] = [0, 0, 0x0e, 0x10, 0, 0, 0, 0, 0x1c, 0x20, 1, 4];
    let mut image = Vec::new();
    let header = |timecnt: u32, typecnt: u32, charcnt: u32| {
        let mut h = [0u8; 44];
        h[..5].copy_from_slice(b"TZif2");
        h[32..36].copy_from_slice(&timecnt.to_be_bytes());
        h[36..40].copy_from_slice(&typecnt.to_be_bytes());
        h[40..44].copy_from_slice(&charcnt.to_be_bytes());
        h
    };

    // Header 1 and a minimal version-1 block (one type, one character).
    image.extend_from_slice(&header(0, 1, 1));
    image.extend_from_slice(&[0; 7]);
    // Header 2 and the 64-bit block.
    image.extend_from_slice(&header(n, 2, 8));
    for i in 0..n {
        image.extend_from_slice(&(1_000_000 + i64::from(i) * 1000).to_be_bytes());
    }
    for i in 0..n {
        image.push((i % 2) as u8);
    }
    image.extend_from_slice(&TYPES);
    image.extend_from_slice(b"AAA\0BBB\0");
    image.extend_from_slice(b"\n\n");
    write_file(name, &image)
}

/// Well-formed files one step beyond a limit are refused (each would otherwise
/// overflow a table); one step inside loads.
fn test_limits() {
    const OVER: [&[u8]; 4] =
        [b"slop-tz-leap", b"slop-tz-257types", b"slop-tz-2001times", b"slop-tz-513chars"];

    expect(
        write_many_transitions(b"slop-tz-2000times", 2000)
            && write_many_transitions(b"slop-tz-2001times", 2001),
        "write the 2000- and 2001-transition files",
    );
    for name in OVER {
        use_file(name);
        expect(zone_is(1700000000, 0, 0, b"UTC"), "a file beyond a limit falls back to UTC");
    }
    use_file(b"slop-tz-256types");
    expect(zone_is(1000255, 255 * 60, 0, b"ZZZ"), "256 time types load");
    use_file(b"slop-tz-2000times");
    expect(
        zone_is(1000000 + 1999 * 1000, 7200, 1, b"BBB")
            && zone_is(1000000 + 1998 * 1000, 3600, 0, b"AAA"),
        "2000 transitions load",
    );
    use_file(b"slop-tz-512chars");
    expect(zone_is(1700000000, 3600, 0, b"AAA"), "512 abbreviation bytes load");

    // A file of exactly 64 KiB is read (and refused for its contents, not its size:
    // the footer may not be that long); one byte more is not read at all. Both give
    // UTC, so what is checked is that neither is taken for the zone it starts as.
    let mut big = TZ_FILES[0].data.to_vec();
    big.resize(65536, b'\n');
    expect(write_file(b"slop-tz-64k", &big), "write a 64 KiB zone file");
    use_file(b"slop-tz-64k");
    expect(zone_is(1700000000, 0, 0, b"UTC"), "a 64 KiB file with a bad footer is UTC");
    big.push(b'\n');
    expect(write_file(b"slop-tz-64k", &big), "write a zone file above 64 KiB");
    use_file(b"slop-tz-64k");
    expect(zone_is(1700000000, 0, 0, b"UTC"), "a file above 64 KiB is UTC");
    expect(fs::unlink(b"slop-tz-64k").is_ok(), "remove the 64 KiB zone file");
}

/// A zone abbreviation longer than a `ZoneName` holds is cut, in `Tm` and in the
/// zone names alike.
fn test_long_abbreviation() {
    // slop-tz-512chars with its abbreviation block (511 bytes and a NUL) filled with
    // letters: one 511-letter abbreviation.
    let mut image: Vec<u8> = TZ_FILES
        .iter()
        .find(|f| f.name == b"slop-tz-512chars")
        .map_or_else(Vec::new, |f| f.data.to_vec());
    expect(!image.is_empty(), "the 512-character file is in the table");
    if image.is_empty() {
        return;
    }
    let l = layout(&image);
    // This file has no indicator arrays, which the layout does not need here.
    expect(l.charcnt == 512 && l.chars + 512 <= image.len(), "its character block is 512 bytes");
    if l.charcnt != 512 || l.chars + 512 > image.len() {
        return;
    }
    image[l.chars..l.chars + 511].fill(b'Q');
    expect(write_file(b"slop-tz-longabbr", &image), "write a zone file with a long abbreviation");
    use_file(b"slop-tz-longabbr");
    expect(
        zone_is(1700000000, 3600, 0, &[b'Q'; ZoneName::MAX]),
        "a 511-letter abbreviation is cut to ZoneName::MAX bytes",
    );
    expect(
        tzname()[0].as_bytes() == [b'Q'; ZoneName::MAX],
        "a 511-letter zone name is cut to ZoneName::MAX bytes",
    );
}

/// Random corruption must never crash, hang or produce out-of-range fields.
fn test_fuzz() {
    const PROBES: [i64; 4] = [-2000000000, 0, 1700000000, 4000000000];
    let mut state: u64 = 0x9e3779b97f4a7c15;
    let mut next = || {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        state
    };
    let mut ok = true;
    let mut runs = 0;

    for file in TZ_FILES {
        for _ in 0..300 {
            let mut image = file.data.to_vec();
            let mut len = image.len() as u64;
            let flips = 1 + next() % 4;
            let mut r = 0;
            for _ in 0..flips {
                r = next();
                image[(r % len) as usize] ^= 1 << ((r >> 32) % 8);
            }
            // The state after the last flip decides on truncation.
            if r % 7 == 0 {
                len = (r >> 20) % len; // sometimes truncate as well
            }
            if !write_file(b"slop-tz-fuzz", &image[..len as usize]) {
                ok = false;
                continue;
            }
            runs += 1;
            use_file(b"slop-tz-fuzz");
            for t in PROBES {
                match localtime(t) {
                    Ok(mut tm) => {
                        if !(0..=59).contains(&tm.sec)
                            || !(0..=59).contains(&tm.min)
                            || !(0..=23).contains(&tm.hour)
                            || !(-89999..=93599).contains(&tm.gmtoff)
                        {
                            ok = false;
                        }
                        let _ = mktime(&mut tm);
                    }
                    Err(_) => ok = false,
                }
            }
        }
    }
    expect(ok, "corrupted TZif files: no crash, sane fields");
    expect(runs == 300 * TZ_FILES.len(), "every fuzz iteration ran");
}

pub fn run() {
    test_clocks();
    test_gmtime();
    test_strftime();
    test_zones();
    test_rfc8536();
    test_rule_periods();
    test_mktime_unclear();
    test_tz_selection();
    test_hostile_files();
    test_limits();
    test_long_abbreviation();
    test_fuzz();
    expect(env::unset(b"TZ").is_ok() && env::unset(b"TZDIR").is_ok(), "unset TZ and TZDIR");
}
