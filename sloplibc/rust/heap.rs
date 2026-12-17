//! The global allocator: sloplibc's `malloc`, `realloc` and `free` (D-065).
//!
//! Larger alignments use `posix_memalign` and the same `free` (D-153).

use core::alloc::{GlobalAlloc, Layout};
use core::ptr;

use crate::ffi;

/// The alignment every `malloc` block has.
pub const MALLOC_ALIGN: usize = 16;

pub struct Heap;

#[global_allocator]
static HEAP: Heap = Heap;

fn over_aligned(layout: &Layout) -> bool {
    layout.align() > MALLOC_ALIGN
}

fn alloc_over_aligned(layout: Layout) -> *mut u8 {
    let mut out = ptr::null_mut();
    // SAFETY: out is writable and the alignment is a power of two above 16.
    if unsafe { ffi::posix_memalign(&mut out, layout.align(), layout.size()) } == 0 {
        out.cast()
    } else {
        ptr::null_mut()
    }
}

// SAFETY: every block comes from sloplibc's allocator, which never hands out the same
// memory twice; over-aligned blocks are aligned as requested (see `alloc_over_aligned`).
unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        if over_aligned(&layout) {
            return alloc_over_aligned(layout);
        }
        // SAFETY: plain C allocation; NULL tells the caller it failed.
        unsafe { ffi::malloc(layout.size()) }.cast()
    }

    unsafe fn dealloc(&self, ptr: *mut u8, _layout: Layout) {
        // SAFETY: both allocation paths return blocks owned by sloplibc.
        unsafe { ffi::free(ptr.cast()) };
    }

    unsafe fn realloc(&self, ptr: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        if !over_aligned(&layout) {
            // SAFETY: `ptr` came from `malloc`; `realloc` keeps 16-byte alignment and
            // leaves the old block alone when it fails.
            return unsafe { ffi::realloc(ptr.cast(), new_size) }.cast();
        }
        let Ok(new_layout) = Layout::from_size_align(new_size, layout.align()) else {
            return ptr::null_mut();
        };
        // SAFETY: as in `alloc` and `dealloc`; the copy covers the smaller size and the
        // two blocks are distinct.
        unsafe {
            let new = alloc_over_aligned(new_layout);
            if !new.is_null() {
                ptr::copy_nonoverlapping(ptr, new, layout.size().min(new_size));
                ffi::free(ptr.cast());
            }
            new
        }
    }
}
