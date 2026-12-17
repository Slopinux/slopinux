//! Startup argument capture for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

pub use super::common::Args;
use crate::ffi::{CStr, OsString, c_char};
use crate::sync::atomic::{AtomicIsize, AtomicPtr, Ordering};

static ARGC: AtomicIsize = AtomicIsize::new(0);
static ARGV: AtomicPtr<*const u8> = AtomicPtr::new(core::ptr::null_mut());

pub unsafe fn init(argc: isize, argv: *const *const u8) {
    // SAFETY: the caller passes the initial process stack for the runtime's
    // lifetime; both stores only publish the immutable startup table.
    ARGC.store(argc, Ordering::Relaxed);
    ARGV.store(argv.cast_mut(), Ordering::Relaxed);
}

pub fn args() -> Args {
    let argv = ARGV.load(Ordering::Relaxed);
    let argc = if argv.is_null() { 0 } else { ARGC.load(Ordering::Relaxed) };
    let mut values = Vec::with_capacity(argc.max(0) as usize);
    for i in 0..argc.max(0) {
        // SAFETY: the captured startup argv has at least argc entries; a NULL
        // entry ends the list because callers may rewrite later slots.
        let p = unsafe { argv.offset(i).read() };
        if p.is_null() {
            break;
        }
        let bytes = unsafe { CStr::from_ptr(p.cast::<c_char>()) }.to_bytes();
        // SAFETY: Slopinux uses the byte-string OsStr representation and
        // accepts arbitrary bytes from argv.
        values.push(unsafe { OsString::from_encoded_bytes_unchecked(bytes.to_vec()) });
    }
    Args::new(values)
}
