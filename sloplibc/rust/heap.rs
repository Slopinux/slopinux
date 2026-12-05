//! The global allocator: sloplibc's `malloc`, `realloc` and `free` (D-065).
//!
//! `malloc` returns 16-byte aligned blocks (D-013). A larger alignment is served by
//! allocating `size + align` bytes and returning the first suitably aligned address
//! at least 8 bytes into the block; the block's own address is stored in the 8 bytes
//! just before the returned one, where `dealloc` finds it.

use core::alloc::{GlobalAlloc, Layout};
use core::mem::size_of;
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

/// # Safety
///
/// `layout.align()` is a power of two above `MALLOC_ALIGN`.
unsafe fn alloc_over_aligned(layout: Layout) -> *mut u8 {
    let align = layout.align();
    let Some(total) = layout.size().checked_add(align) else {
        return ptr::null_mut();
    };
    // SAFETY: plain C allocation; the result is checked for NULL.
    let block = unsafe { ffi::malloc(total) }.cast::<u8>();
    if block.is_null() {
        return ptr::null_mut();
    }
    // `block` is 16-byte aligned and `align` is at least 32, so rounding `block + 8` up
    // to `align` moves at most `align` bytes, and at least 8 bytes lie before the
    // result. The result plus `size` stays inside the `size + align` bytes allocated.
    let base = block as usize;
    let aligned = (base + size_of::<usize>() + align - 1) & !(align - 1);
    let offset = aligned - base;
    // SAFETY: `offset` is at most `align`, so `block + offset` and the word before it
    // lie inside the block (see above).
    unsafe {
        let user = block.add(offset);
        user.cast::<*mut u8>().sub(1).write_unaligned(block);
        user
    }
}

/// # Safety
///
/// `user` came from `alloc_over_aligned`.
unsafe fn free_over_aligned(user: *mut u8) {
    // SAFETY: `alloc_over_aligned` stored the block's address in the word before `user`.
    unsafe {
        let block = user.cast::<*mut u8>().sub(1).read_unaligned();
        ffi::free(block.cast());
    }
}

// SAFETY: every block comes from sloplibc's allocator, which never hands out the same
// memory twice; over-aligned blocks are aligned as requested (see `alloc_over_aligned`).
unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        if over_aligned(&layout) {
            // SAFETY: the alignment is a power of two above MALLOC_ALIGN.
            return unsafe { alloc_over_aligned(layout) };
        }
        // SAFETY: plain C allocation; NULL tells the caller it failed.
        unsafe { ffi::malloc(layout.size()) }.cast()
    }

    unsafe fn dealloc(&self, ptr: *mut u8, layout: Layout) {
        if over_aligned(&layout) {
            // SAFETY: the caller allocated `ptr` with this layout, so through `alloc`'s
            // over-aligned path.
            unsafe { free_over_aligned(ptr) };
        } else {
            // SAFETY: the caller allocated `ptr` with `malloc` and frees it once.
            unsafe { ffi::free(ptr.cast()) };
        }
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
                free_over_aligned(ptr);
            }
            new
        }
    }
}
