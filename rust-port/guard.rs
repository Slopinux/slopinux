use crate::{cell::Cell, ptr};

unsafe extern "C" {
    fn __cxa_thread_atexit_impl(
        callback: unsafe extern "C" fn(*mut u8), arg: *mut u8, dso: *mut u8,
    ) -> i32;
}

#[thread_local]
static ARMED: Cell<bool> = Cell::new(false);

unsafe extern "C" fn cleanup(_: *mut u8) {
    // SAFETY: sloplibc invokes the callback once on its registering thread
    // after main or the worker returns, while TLS is still mapped.
    unsafe { crate::sys::thread_local::destructors::run() };
    ARMED.set(false);
    crate::rt::thread_cleanup();
}

pub fn enable() {
    if !ARMED.replace(true) {
        // SAFETY: static binary; the callback uses neither pointer.
        if unsafe { __cxa_thread_atexit_impl(cleanup, ptr::null_mut(), ptr::null_mut()) } != 0 {
            rtabort!("sloplibc: TLS cleanup registration failed");
        }
    }
}
