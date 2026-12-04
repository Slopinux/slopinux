//! Time zones: [`tzset`], [`localtime`], [`mktime`] and the zone names and offsets
//! behind C's `tzname`, `timezone` and `daylight` (C17 7.27.3, POSIX), D-016.
//!
//! The environment variable `TZ` selects the zone:
//!
//! | `TZ`          | zone                                                    |
//! |---------------|---------------------------------------------------------|
//! | unset         | `/etc/localtime` if it is a valid TZif file, else UTC   |
//! | `""`          | UTC                                                     |
//! | `":name"`     | a TZif file only                                        |
//! | anything else | a TZif file if one loads, else a POSIX TZ string        |
//!
//! A file name is absolute, or relative to `TZDIR` (default `/usr/share/zoneinfo`); a
//! relative name with a `..` component is refused. Anything that does not load or
//! parse gives UTC.
//!
//! The zone is process-wide state, as in C. An explicit [`tzset`] always re-reads it,
//! so a program can pick up a replaced zone file; the implicit update in
//! [`localtime`] and [`mktime`] (and so in `strftime`'s `%s`) does nothing while `TZ`
//! is unchanged. Nothing in this module allocates.

mod mktime;
mod posix;
mod tzif;

use self::posix::PosixTz;
use self::tzif::Table;
use super::calendar::{fill_tm, tm_to_seconds, Tm, ZoneName};
use crate::env;
use crate::errno::Result;
use crate::global::Global;

/// Longest `TZ` value used, exclusive; a longer one gives UTC.
const MAX_VALUE: usize = 1024;
/// Longest zone file path, exclusive.
const MAX_PATH: usize = 1024;
const DEFAULT_TZDIR: &[u8] = b"/usr/share/zoneinfo";

/// What applies at one instant.
struct ZoneInfo {
    /// Seconds east of UTC.
    off: i64,
    isdst: bool,
    abbr: ZoneName,
}

/// The selected zone and what it was selected from.
struct State {
    /// The fields below match the cached `TZ` value.
    valid: bool,
    /// `TZ` was set when cached.
    tz_set: bool,
    /// The `TZ` value was too long to cache (and to use).
    tz_long: bool,
    tz_value: [u8; MAX_VALUE],
    tz_len: usize,

    /// A TZif file is loaded into [`TABLE`].
    file: bool,
    /// A POSIX TZ string or the footer of the loaded file.
    rule: Option<PosixTz>,

    names: [ZoneName; 2],
    timezone: i64,
    daylight: bool,
}

static STATE: Global<State> = Global::new(State {
    valid: false,
    tz_set: false,
    tz_long: false,
    tz_value: [0; MAX_VALUE],
    tz_len: 0,
    file: false,
    rule: None,
    names: [ZoneName::UTC; 2],
    timezone: 0,
    daylight: false,
});

/// The tables of the loaded TZif file. A separate static because it is large and
/// all zeros before use, so it takes no room in the program file.
static TABLE: Global<Table> = Global::new(Table::new());

/// The loaded zone, for the lookups in [`localtime`] and [`mktime`].
struct Zone<'a> {
    /// The file's tables, if a TZif file is loaded.
    table: Option<&'a Table>,
    rule: Option<&'a PosixTz>,
}

impl Zone<'_> {
    /// Offset, DST flag and abbreviation in effect at `t` (UTC).
    fn at(&self, t: i64) -> ZoneInfo {
        if let Some(table) = self.table {
            let times = &table.times[..table.timecnt];
            if let (Some(rule), true) = (self.rule, times.last().is_none_or(|&last| t >= last)) {
                return rule.info(t);
            }
            // Transitions at or before t. Before the first one, time type 0 applies.
            let reached = times.partition_point(|&at| at <= t);
            let i = if reached == 0 { 0 } else { usize::from(table.idx[reached - 1]) };
            return ZoneInfo {
                off: table.type_off[i],
                isdst: table.type_dst[i],
                abbr: ZoneName::new(table.abbr(i)),
            };
        }
        match self.rule {
            Some(rule) => rule.info(t),
            None => ZoneInfo { off: 0, isdst: false, abbr: ZoneName::UTC },
        }
    }

    /// Broken-down local time of `t`.
    fn local(&self, t: i64) -> Result<Tm> {
        let info = self.at(t);
        fill_tm(t, info.off, info.isdst, info.abbr)
    }
}

/// An environment variable copied into a caller's buffer.
#[derive(Copy, Clone, PartialEq, Eq)]
enum EnvValue {
    Unset,
    /// Set, but as long as the buffer or longer.
    Long,
    /// Set; the value is the first `n` bytes of the buffer.
    Set(usize),
}

/// Copies the value of `name` into `buf` without allocating (the first definition
/// counts, as for `env::get`).
fn env_copy(name: &[u8], buf: &mut [u8]) -> EnvValue {
    let mut result = EnvValue::Unset;
    env::for_each(|entry| {
        if result != EnvValue::Unset {
            return;
        }
        let Some(value) = entry.strip_prefix(name).and_then(|rest| rest.strip_prefix(b"=")) else {
            return;
        };
        result = if value.len() >= buf.len() {
            EnvValue::Long
        } else {
            buf[..value.len()].copy_from_slice(value);
            EnvValue::Set(value.len())
        };
    });
    result
}

/// Loads the zone file `name` into `table`. Returns its footer rule, or `None` if it
/// cannot be used.
fn load_file(name: &[u8], table: &mut Table) -> Option<Option<PosixTz>> {
    if name.is_empty() {
        return None;
    }
    if name[0] == b'/' {
        if name.len() >= MAX_PATH {
            return None;
        }
        return tzif::load(name, table);
    }

    let mut dir = [0u8; MAX_PATH];
    let dir = match env_copy(b"TZDIR", &mut dir) {
        EnvValue::Unset | EnvValue::Set(0) => DEFAULT_TZDIR,
        EnvValue::Set(n) => &dir[..n],
        EnvValue::Long => return None,
    };
    // A relative name may not leave TZDIR.
    if name.split(|&b| b == b'/').any(|part| part == b"..") {
        return None;
    }
    let len = dir.len() + 1 + name.len();
    if len >= MAX_PATH {
        return None;
    }
    let mut path = [0u8; MAX_PATH];
    path[..dir.len()].copy_from_slice(dir);
    path[dir.len()] = b'/';
    path[dir.len() + 1..len].copy_from_slice(name);
    tzif::load(&path[..len], table)
}

/// Works out the names and offsets C keeps in `tzname`, `timezone` and `daylight`.
fn set_globals(state: &mut State, table: &Table) {
    let mut std = ZoneName::UTC;
    let mut dst = None;
    let mut std_off = 0;
    let mut any_dst = false;

    if state.file {
        // The types of the latest transitions name the zone; type 0 if none.
        std = ZoneName::new(table.abbr(0));
        std_off = table.type_off[0];
        any_dst = table.type_dst[..table.typecnt].contains(&true);
        let latest = |want_dst: bool| {
            table.idx[..table.timecnt]
                .iter()
                .rev()
                .map(|&k| usize::from(k))
                .find(|&k| table.type_dst[k] == want_dst)
        };
        if let Some(k) = latest(false) {
            std = ZoneName::new(table.abbr(k));
            std_off = table.type_off[k];
        }
        if let Some(k) = latest(true) {
            dst = Some(ZoneName::new(table.abbr(k)));
        }
    }
    if let Some(rule) = &state.rule {
        std = rule.std;
        std_off = rule.std_off;
        if let Some(rule_dst) = &rule.dst {
            dst = Some(rule_dst.name);
            any_dst = true;
        }
    }
    state.names = [std, dst.unwrap_or(std)];
    state.timezone = -std_off;
    state.daylight = any_dst;
}

/// Loads the zone `TZ` names. With `force` false nothing happens if `TZ` is unchanged
/// since the last call.
fn update(state: &mut State, table: &mut Table, force: bool) {
    let mut buf = [0u8; MAX_VALUE];
    let value = env_copy(b"TZ", &mut buf);

    if !force && state.valid && !state.tz_long {
        let unchanged = match value {
            EnvValue::Unset => !state.tz_set,
            EnvValue::Set(n) => state.tz_set && buf[..n] == state.tz_value[..state.tz_len],
            EnvValue::Long => false,
        };
        if unchanged {
            return;
        }
    }

    state.tz_set = value != EnvValue::Unset;
    state.tz_long = value == EnvValue::Long;
    if let EnvValue::Set(n) = value {
        state.tz_value[..n].copy_from_slice(&buf[..n]);
        state.tz_len = n;
    }
    state.valid = true;

    // Until something below loads: UTC.
    state.file = false;
    state.rule = None;
    let loaded = match value {
        EnvValue::Unset => load_file(b"/etc/localtime", table),
        EnvValue::Long | EnvValue::Set(0) => None,
        EnvValue::Set(n) if buf[0] == b':' => load_file(&buf[1..n], table),
        EnvValue::Set(n) => {
            let loaded = load_file(&buf[..n], table);
            if loaded.is_none() {
                state.rule = PosixTz::parse(&buf[..n]);
            }
            loaded
        }
    };
    match loaded {
        Some(footer) => {
            state.file = true;
            state.rule = footer;
        }
        // A rejected file may have left partial data behind.
        None => table.clear(),
    }
    set_globals(state, table);
}

/// Runs `f` with the current zone, after the implicit or forced update.
fn with_zone<R>(force: bool, f: impl FnOnce(&Zone<'_>) -> R) -> R {
    STATE.with(|state| {
        TABLE.with(|table| {
            update(state, table, force);
            f(&Zone { table: state.file.then_some(&*table), rule: state.rule.as_ref() })
        })
    })
}

/// Re-reads the zone that `TZ` names, even if `TZ` has not changed.
pub fn tzset() {
    with_zone(true, |_| ());
}

/// Broken-down local time of `t` seconds since the epoch, in the zone `TZ` selects.
/// Fails with `EOVERFLOW` if the year does not fit in an `i32`.
pub fn localtime(t: i64) -> Result<Tm> {
    with_zone(false, |zone| zone.local(t))
}

/// The inverse of [`localtime`]: seconds since the epoch of the local time in `tm`.
///
/// Only `sec`, `min`, `hour`, `mday`, `mon`, `year` and `isdst` are read;
/// out-of-range values are normalised as in [`super::timegm`]. On success `tm` is
/// replaced by the normalised time, as `localtime` returns it. Fails with
/// `EOVERFLOW`, leaving `tm` alone, if the resulting year does not fit in an `i32`.
///
/// A wall-clock time can match zero instants (skipped by a forward jump), one, or two
/// (repeated by a backward jump):
///
/// - `isdst >= 0` asks for the instant with that DST flag; of several, the earliest.
///   If there is none, the flag is taken as a statement about the offset (POSIX:
///   mktime "presumes" DST is or is not in effect): the offset with that flag nearest
///   in time is used, looking up to 536 days away. A zone with no such offset at all
///   gets the conventional one: an hour ahead of the offset found for DST, an hour
///   behind for standard time.
/// - `isdst < 0` gives the earliest instant; in a gap, the offset in effect just
///   before it is used, so the result lands after the gap.
pub fn mktime(tm: &mut Tm) -> Result<i64> {
    with_zone(false, |zone| {
        let t = mktime::solve(zone, tm_to_seconds(tm), tm.isdst);
        *tm = zone.local(t)?;
        Ok(t)
    })
}

/// The zone's standard and daylight abbreviations (C's `tzname`), as the last
/// [`tzset`], [`localtime`] or [`mktime`] left them; both "UTC" before the first. A
/// zone without daylight saving time repeats the standard name.
pub fn tzname() -> [ZoneName; 2] {
    STATE.with(|state| state.names)
}

/// Seconds west of UTC of the zone's standard time (C's `timezone`), as the last
/// [`tzset`], [`localtime`] or [`mktime`] left it.
pub fn timezone() -> i64 {
    STATE.with(|state| state.timezone)
}

/// True if the zone ever uses daylight saving time (C's `daylight`), as the last
/// [`tzset`], [`localtime`] or [`mktime`] left it.
pub fn daylight() -> bool {
    STATE.with(|state| state.daylight)
}
