use crate::{alloc::Layout, ptr};

unsafe extern "C" {
    fn posix_memalign(slot: *mut *mut u8, alignment: usize, size: usize) -> i32;
    fn free(p: *mut u8);
}

pub unsafe fn alloc(layout: Layout) -> *mut u8 {
    let mut p = ptr::null_mut();
    // SAFETY: Layout guarantees power-of-two alignment. D-153 accepts at least
    // one pointer width and returns memory owned by sloplibc on success.
    let rc = unsafe { posix_memalign(&mut p, layout.align().max(size_of::<usize>()), layout.size()) };
    if rc == 0 { p } else { ptr::null_mut() }
}

pub unsafe fn alloc_zeroed(layout: Layout) -> *mut u8 {
    // SAFETY: the successful allocation spans layout.size() writable bytes.
    unsafe {
        let p = alloc(layout);
        if !p.is_null() {
            p.write_bytes(0, layout.size());
        }
        p
    }
}

pub unsafe fn dealloc(p: *mut u8, _: Layout) {
    // SAFETY: GlobalAlloc transfers this allocation back to its owner.
    unsafe { free(p) }
}

pub unsafe fn realloc(p: *mut u8, layout: Layout, size: usize) -> *mut u8 {
    // SAFETY: forward the GlobalAlloc contract, preserving over-alignment.
    unsafe { super::realloc_fallback(p, layout, size) }
}
