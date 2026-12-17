use crate::{ffi::CStr, io, mem, num::NonZero, ptr, thread::ThreadInit, time::Duration};

pub const DEFAULT_MIN_STACK_SIZE: usize = 2 * 1024 * 1024;
pub struct Thread(u64);

unsafe extern "C" {
    fn slop_std_spawn(id: *mut u64, size: usize, entry: extern "C" fn(*mut u8) -> *mut u8,
                      arg: *mut u8) -> i32;
    fn pthread_join(id: u64, dest: *mut *mut u8) -> i32;
    fn pthread_detach(id: u64) -> i32;
    fn slop_std_tid() -> i64;
    fn slop_std_name(name: *const i8) -> i32;
    fn slop_std_yield() -> i32;
    fn nanosleep(request: *const [i64; 2], remaining: *mut [i64; 2]) -> i32;
}

extern "C" fn start(data: *mut u8) -> *mut u8 {
    // SAFETY: exactly one worker receives the Box on successful spawn.
    let task = unsafe { Box::from_raw(data.cast::<ThreadInit>()) };
    task.init()();
    ptr::null_mut()
}

impl Thread {
    pub unsafe fn new(stack: usize, init: Box<ThreadInit>) -> io::Result<Self> {
        let mut id = 0;
        let raw = Box::into_raw(init);
        // SAFETY: the caller guarantees captured lifetimes until join; on
        // failure the worker never started and ownership stays here.
        let rc = unsafe { slop_std_spawn(&mut id, stack, start, raw.cast()) };
        if rc != 0 {
            unsafe { drop(Box::from_raw(raw)) };
            return Err(io::Error::from_raw_os_error(rc));
        }
        Ok(Self(id))
    }

    pub fn join(self) {
        // SAFETY: the handle is unique and Rust owns the return packet.
        if unsafe { pthread_join(self.0, ptr::null_mut()) } != 0 {
            rtabort!("sloplibc: join failed");
        }
        mem::forget(self);
    }
}

impl Drop for Thread {
    fn drop(&mut self) {
        // SAFETY: join consumes the handle without running Drop.
        if unsafe { pthread_detach(self.0) } != 0 {
            rtabort!("sloplibc: detach failed");
        }
    }
}

pub fn current_os_id() -> Option<u64> {
    let id = unsafe { slop_std_tid() };
    (id > 0).then_some(id as u64)
}

pub fn available_parallelism() -> io::Result<NonZero<usize>> {
    Err(io::Error::UNKNOWN_THREAD_COUNT)
}

pub fn set_name(name: &CStr) {
    // SAFETY: prctl copies from the C string synchronously. Naming is best effort.
    let _ = unsafe { slop_std_name(name.as_ptr()) };
}

pub fn yield_now() {
    if unsafe { slop_std_yield() } != 0 {
        rtabort!("sloplibc: sched_yield failed");
    }
}

pub fn sleep(mut delay: Duration) {
    while !delay.is_zero() {
        let chunk = delay.min(Duration::from_secs(i32::MAX as u64));
        let mut req = [chunk.as_secs() as i64, chunk.subsec_nanos() as i64];
        let mut rem = [0; 2];
        // SAFETY: two distinct x86_64 timespec buffers live across the call.
        while unsafe { nanosleep(&req, &mut rem) } != 0 {
            if io::Error::last_os_error().kind() != io::ErrorKind::Interrupted {
                rtabort!("sloplibc: nanosleep failed");
            }
            req = rem;
        }
        delay -= chunk;
    }
}
