use crate::io;
use crate::sys::io::errno as os_errno;
use crate::time::Duration;

const NSEC_PER_SEC: u32 = 1_000_000_000;

unsafe extern "C" {
    fn slop_std_clock_gettime(clock_id: i32, sec: *mut i64, nsec: *mut i64) -> i32;
}

fn now_parts(clock: i32) -> (i64, u32) {
    let mut sec = 0i64;
    let mut nsec = 0i64;
    // SAFETY: both pointers point to initialized locals for this call.
    if unsafe { slop_std_clock_gettime(clock, &mut sec, &mut nsec) } != 0 {
        let _ = os_errno();
        rtabort!("sloplibc: clock_gettime failed");
    }
    if nsec < 0 || nsec >= NSEC_PER_SEC as i64 {
        rtabort!("sloplibc: invalid clock nanoseconds");
    }
    (sec, nsec as u32)
}

#[derive(Copy, Clone, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct SystemTime {
    sec: i64,
    nsec: u32,
}

#[derive(Copy, Clone, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct Instant {
    sec: i64,
    nsec: u32,
}

pub const UNIX_EPOCH: SystemTime = SystemTime { sec: 0, nsec: 0 };

fn sub_parts(a: (i64, u32), b: (i64, u32)) -> Result<Duration, Duration> {
    if a >= b {
        let (sec, nsec) = if a.1 >= b.1 {
            ((a.0 as i128 - b.0 as i128) as u64, a.1 - b.1)
        } else {
            ((a.0 as i128 - b.0 as i128 - 1) as u64, a.1 + NSEC_PER_SEC - b.1)
        };
        Ok(Duration::new(sec, nsec))
    } else {
        Err(sub_parts(b, a).unwrap_or(Duration::ZERO))
    }
}

fn checked_add(sec: i64, nsec: u32, d: Duration) -> Option<(i64, u32)> {
    let added = i64::try_from(d.as_secs()).ok()?;
    let mut total_sec = sec.checked_add(added)?;
    let mut total_nsec = nsec.checked_add(d.subsec_nanos())?;
    if total_nsec >= NSEC_PER_SEC {
        total_nsec -= NSEC_PER_SEC;
        total_sec = total_sec.checked_add(1)?;
    }
    Some((total_sec, total_nsec))
}

fn checked_sub(sec: i64, nsec: u32, d: Duration) -> Option<(i64, u32)> {
    let sub = i64::try_from(d.as_secs()).ok()?;
    let mut total_sec = sec.checked_sub(sub)?;
    let dn = d.subsec_nanos() as i64;
    let mut total_nsec = nsec as i64 - dn;
    if total_nsec < 0 {
        total_nsec += NSEC_PER_SEC as i64;
        total_sec = total_sec.checked_sub(1)?;
    }
    Some((total_sec, total_nsec as u32))
}

impl SystemTime {
    pub const MAX: SystemTime = SystemTime { sec: i64::MAX, nsec: NSEC_PER_SEC - 1 };
    pub const MIN: SystemTime = SystemTime { sec: i64::MIN, nsec: 0 };

    pub(crate) fn to_parts(&self) -> (i64, u32) {
        (self.sec, self.nsec)
    }

    pub(crate) fn from_parts(sec: i64, nsec: u32) -> io::Result<SystemTime> {
        if nsec >= NSEC_PER_SEC {
            return Err(io::const_error!(io::ErrorKind::InvalidData, "invalid timestamp"));
        }
        Ok(SystemTime { sec, nsec })
    }

    pub fn now() -> SystemTime {
        let (sec, nsec) = now_parts(0);
        SystemTime { sec, nsec }
    }

    pub fn sub_time(&self, other: &SystemTime) -> Result<Duration, Duration> {
        sub_parts((self.sec, self.nsec), (other.sec, other.nsec))
    }

    pub fn checked_add_duration(&self, d: &Duration) -> Option<SystemTime> {
        checked_add(self.sec, self.nsec, *d).map(|(sec, nsec)| SystemTime { sec, nsec })
    }

    pub fn checked_sub_duration(&self, d: &Duration) -> Option<SystemTime> {
        checked_sub(self.sec, self.nsec, *d).map(|(sec, nsec)| SystemTime { sec, nsec })
    }
}

impl core::fmt::Debug for SystemTime {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("SystemTime")
            .field("tv_sec", &self.sec)
            .field("tv_nsec", &self.nsec)
            .finish()
    }
}

impl Instant {
    pub fn now() -> Instant {
        let (sec, nsec) = now_parts(1);
        Instant { sec, nsec }
    }

    pub fn checked_sub_instant(&self, other: &Instant) -> Option<Duration> {
        sub_parts((self.sec, self.nsec), (other.sec, other.nsec)).ok()
    }

    pub fn checked_add_duration(&self, d: &Duration) -> Option<Instant> {
        checked_add(self.sec, self.nsec, *d).map(|(sec, nsec)| Instant { sec, nsec })
    }

    pub fn checked_sub_duration(&self, d: &Duration) -> Option<Instant> {
        checked_sub(self.sec, self.nsec, *d).map(|(sec, nsec)| Instant { sec, nsec })
    }
}

impl core::fmt::Debug for Instant {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("Instant")
            .field("tv_sec", &self.sec)
            .field("tv_nsec", &self.nsec)
            .finish()
    }
}
