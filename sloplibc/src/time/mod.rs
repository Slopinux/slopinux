//! Clocks and sleeping (clock_gettime(2), nanosleep(2); D-016). Calendar time, time
//! zones and formatting live in the submodules.

mod calendar;
mod strftime;
mod tz;

pub use self::calendar::{gmtime, timegm, Tm, ZoneName};
pub use self::strftime::{strftime, strftime_append};
pub use self::tz::{daylight, localtime, mktime, timezone, tzname, tzset};

use crate::arch::{syscall2, SYS_CLOCK_GETTIME, SYS_NANOSLEEP};
use crate::errno::{check, Errno, Result};

/// Seconds and nanoseconds: the kernel's `struct timespec` on x86_64.
#[repr(C)]
#[derive(Copy, Clone, PartialEq, Eq, Debug, Default)]
pub struct Timespec {
    pub tv_sec: i64,
    pub tv_nsec: i64,
}

const _: () = assert!(core::mem::size_of::<Timespec>() == 16);

pub const CLOCK_REALTIME: i32 = 0;
pub const CLOCK_MONOTONIC: i32 = 1;
pub const CLOCK_PROCESS_CPUTIME_ID: i32 = 2;
pub const CLOCK_THREAD_CPUTIME_ID: i32 = 3;

/// Units per second of the value [`clock`] returns.
pub const CLOCKS_PER_SEC: i64 = 1_000_000;

/// Reads the clock `clock_id`.
pub fn clock_gettime(clock_id: i32) -> Result<Timespec> {
    let mut ts = Timespec::default();
    // SAFETY: the kernel writes one timespec.
    check(unsafe {
        syscall2(SYS_CLOCK_GETTIME, clock_id as usize, &mut ts as *mut Timespec as usize)
    })?;
    Ok(ts)
}

/// Seconds since the Unix epoch.
pub fn time() -> Result<i64> {
    clock_gettime(CLOCK_REALTIME).map(|ts| ts.tv_sec)
}

/// Processor time used by the process, in microseconds (`CLOCKS_PER_SEC` is 10^6).
/// `None` if it cannot be read or does not fit.
pub fn clock() -> Option<i64> {
    let ts = clock_gettime(CLOCK_PROCESS_CPUTIME_ID).ok()?;
    ts.tv_sec.checked_mul(CLOCKS_PER_SEC)?.checked_add(ts.tv_nsec / 1000)
}

/// Sleeps for `request`. If a signal interrupts the sleep, fails with `EINTR` and
/// the time that was left.
pub fn nanosleep(request: &Timespec) -> core::result::Result<(), (Errno, Timespec)> {
    let mut remaining = Timespec::default();
    // SAFETY: the kernel reads one timespec and may write the other.
    check(unsafe {
        syscall2(
            SYS_NANOSLEEP,
            request as *const Timespec as usize,
            &mut remaining as *mut Timespec as usize,
        )
    })
    .map(|_| ())
    .map_err(|error| (error, remaining))
}

/// Sleeps for `seconds`. Returns 0, or the seconds left (rounded up) if a signal
/// interrupted the sleep.
pub fn sleep(seconds: u32) -> u32 {
    let request = Timespec { tv_sec: i64::from(seconds), tv_nsec: 0 };
    match nanosleep(&request) {
        Ok(()) => 0,
        Err((_, left)) => {
            let whole = u32::try_from(left.tv_sec).unwrap_or(0);
            whole.saturating_add(u32::from(left.tv_nsec > 0))
        }
    }
}

/// `time1 - time0` in seconds. Exact for any difference up to 2^53 seconds: the
/// subtraction is done in integers when that cannot overflow, otherwise in `f64`.
pub fn difftime(time1: i64, time0: i64) -> f64 {
    match time1.checked_sub(time0) {
        Some(difference) => difference as f64,
        None => time1 as f64 - time0 as f64,
    }
}
