//! What the Rust language runtime needs from Slopinux besides the allocator (D-065).

use core::panic::PanicInfo;
use core::sync::atomic::{AtomicBool, Ordering};

use crate::{ffi, io};

static PANICKING: AtomicBool = AtomicBool::new(false);

/// A panic is a bug, never input handling. It prints one line on standard error,
/// `sloplibc: panic at FILE:LINE:COL: MESSAGE`, and ends the process with SIGABRT
/// through `abort`, which does not flush anything. A panic while that line is being
/// formatted prints a fixed line and aborts as well.
#[panic_handler]
fn panic(info: &PanicInfo<'_>) -> ! {
    if PANICKING.swap(true, Ordering::Relaxed) {
        let _ = io::write_all(2, b"sloplibc: panic while panicking\n");
        // SAFETY: abort takes no arguments and does not return.
        unsafe { ffi::abort() }
    }
    // Nothing more can be done if standard error is unusable.
    let _ = match info.location() {
        Some(at) => io::err(format_args!(
            "sloplibc: panic at {}:{}:{}: {}\n",
            at.file(),
            at.line(),
            at.column(),
            info.message()
        )),
        None => io::err(format_args!("sloplibc: panic: {}\n", info.message())),
    };
    // SAFETY: as above.
    unsafe { ffi::abort() }
}

/// The toolchain's prebuilt `core` and `alloc` are compiled for unwinding, so they
/// name a personality routine and `_Unwind_Resume`. Nothing unwinds with
/// `panic = "abort"`; if either is ever reached, the process aborts.
#[no_mangle]
pub extern "C" fn rust_eh_personality() {
    // SAFETY: as above.
    unsafe { ffi::abort() }
}

/// See [`rust_eh_personality`].
#[no_mangle]
pub extern "C" fn _Unwind_Resume() -> ! {
    // SAFETY: as above.
    unsafe { ffi::abort() }
}
