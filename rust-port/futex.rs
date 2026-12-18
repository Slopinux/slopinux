use crate::{sync::atomic::AtomicU32, time::Duration};

pub type Primitive = u32;
pub type SmallPrimitive = u32;
pub type Futex = AtomicU32;
pub type SmallFutex = AtomicU32;

unsafe extern "C" {
    fn slop_std_futex(addr: *mut u32, op: i32, val: u32, timeout: *const [i64; 2]) -> i64;
}

fn call(word: &Futex, op: i32, val: u32, timeout: Option<Duration>) -> i64 {
    let ts = timeout.map(|d| [d.as_secs().min(i64::MAX as u64) as i64, d.subsec_nanos() as i64]);
    // SAFETY: aligned atomic and optional x86_64 timespec live through the
    // synchronous SYS_futex call. All these waits are process-private.
    unsafe {
        slop_std_futex(word.as_ptr(), op, val,
                       ts.as_ref().map_or(crate::ptr::null(), crate::ptr::from_ref))
    }
}

pub fn futex_wait(word: &Futex, expected: u32, timeout: Option<Duration>) -> bool {
    match call(word, 0, expected, timeout) {
        -110 => false,
        0 | -11 | -4 => true, // woke, value changed or spurious wake on EINTR
        _ => rtabort!("sloplibc: futex wait failed"),
    }
}

fn wake(word: &Futex, n: u32) -> bool {
    let result = call(word, 1, n, None);
    if result < 0 {
        rtabort!("sloplibc: futex wake failed");
    }
    result != 0
}

pub fn futex_wake(word: &Futex) -> bool { wake(word, 1) }
pub fn futex_wake_all(word: &Futex) { wake(word, i32::MAX as u32); }
