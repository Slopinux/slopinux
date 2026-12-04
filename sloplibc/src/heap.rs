//! The Slopinux single-threaded heap allocator (D-013).
//!
//! A first-fit free list over a `brk(2)`-grown arena. Every block starts with a
//! header, so payloads are 16-byte aligned. Blocks are never returned to the kernel;
//! the default build coalesces neighbours. This is a small, auditable allocator, not a
//! hardened one: metadata sits next to the payload, so heap overflows are not detected
//! in the default build.
//!
//! Built with `--cfg slop_malloc_debug` (the debug mode used by the tests), 16-byte
//! guard canaries surround every payload, freed payloads are poisoned, coalescing is
//! skipped so each freed block keeps its poison, and an invalid free, double free,
//! canary overwrite or write into freed memory prints a diagnostic and exits with
//! status 134.
//!
//! The allocator is the program's `#[global_allocator]`, which is what makes `alloc`
//! (`Vec`, `Box`, `String`) usable. The C-shaped functions (`malloc`, `calloc`,
//! `realloc`, `free`) are the allocator itself and are public for code that manages
//! raw memory and for the allocator's tests.

use core::alloc::{GlobalAlloc, Layout};
use core::cell::UnsafeCell;
use core::ptr;

use crate::arch::{syscall1, SYS_BRK};
use crate::errno::syscall_failed;

/// Alignment of every payload.
pub const ALIGNMENT: usize = 16;
const BLOCK_MAGIC: usize = 0x534c_4f42; // "SLOB"
const HEAP_CHUNK: usize = 64 * 1024;
const PAGE_SIZE: usize = 4096;
const USER_ADDR_MAX: usize = 0x0000_7fff_ffff_ffff; // x86_64 user address space

#[cfg(slop_malloc_debug)]
const CANARY_SIZE: usize = 16;
#[cfg(slop_malloc_debug)]
const DEBUG_POISON: u8 = 0xDD;
#[cfg(slop_malloc_debug)]
const DEBUG_CANARY: u8 = 0xA5;

#[repr(C)]
struct Block {
    magic: usize,
    /// Payload area bytes (debug: canaries included).
    size: usize,
    next: *mut Block,
    free: usize,
    /// Aligned user bytes; 0 for a never-used free block.
    #[cfg(slop_malloc_debug)]
    user_size: usize,
    /// Exact requested bytes; the trailing canary starts here.
    #[cfg(slop_malloc_debug)]
    requested: usize,
}

/// The payload starts right after the header and must stay 16-byte aligned.
const BLOCK_HEADER: usize = core::mem::size_of::<Block>();

#[cfg(slop_malloc_debug)]
const _: () = assert!(BLOCK_HEADER == 48, "debug block header must be 48 bytes");
#[cfg(not(slop_malloc_debug))]
const _: () = assert!(BLOCK_HEADER == 32, "block header must be 32 bytes");
const _: () = assert!(ALIGNMENT.is_multiple_of(core::mem::align_of::<Block>()));

struct Arena {
    head: *mut Block,
    tail: *mut Block,
}

struct ArenaCell(UnsafeCell<Arena>);

// SAFETY: Slopinux processes are single-threaded with no asynchronous signal handlers
// (see crate::global), so the arena is never accessed concurrently, and no allocator
// function calls back into the allocator while it holds the arena.
unsafe impl Sync for ArenaCell {}

static ARENA: ArenaCell = ArenaCell(UnsafeCell::new(Arena {
    head: ptr::null_mut(),
    tail: ptr::null_mut(),
}));

/// # Safety
/// The returned reference must not outlive the calling allocator function, and no
/// second reference may be created while it is live.
unsafe fn arena() -> &'static mut Arena {
    // SAFETY: see ArenaCell; each public entry point creates exactly one reference.
    unsafe { &mut *ARENA.0.get() }
}

/// Called on detected corruption; does not allocate.
#[cfg(slop_malloc_debug)]
fn heap_fatal(what: &str) -> ! {
    let _ = crate::fd::write_all(2, b"sloplibc: heap corruption detected: ");
    let _ = crate::fd::write_all(2, what.as_bytes());
    let _ = crate::fd::write_all(2, b"\n");
    crate::rt::_exit(134)
}

unsafe fn block_payload(b: *mut Block) -> *mut u8 {
    // SAFETY: a block header is always followed by its payload area.
    unsafe { b.cast::<u8>().add(BLOCK_HEADER) }
}

unsafe fn block_from_user(p: *mut u8) -> *mut Block {
    #[cfg(slop_malloc_debug)]
    // SAFETY: a user pointer sits one header and one canary after its block.
    unsafe {
        p.sub(BLOCK_HEADER + CANARY_SIZE).cast::<Block>()
    }
    #[cfg(not(slop_malloc_debug))]
    // SAFETY: a user pointer sits one header after its block.
    unsafe {
        p.sub(BLOCK_HEADER).cast::<Block>()
    }
}

#[cfg(slop_malloc_debug)]
unsafe fn debug_canary_init(b: *mut Block) {
    // SAFETY: the block is in use, so its payload area holds a leading canary,
    // `requested` user bytes and trailing slack, all inside `size`.
    unsafe {
        let payload = block_payload(b);
        ptr::write_bytes(payload, DEBUG_CANARY, CANARY_SIZE);
        ptr::write_bytes(
            payload.add(CANARY_SIZE + (*b).requested),
            DEBUG_CANARY,
            (*b).size - CANARY_SIZE - (*b).requested,
        );
    }
}

#[cfg(slop_malloc_debug)]
unsafe fn debug_canary_check(b: *mut Block) {
    // SAFETY: as in debug_canary_init.
    unsafe {
        let before = block_payload(b);
        let after = before.add(CANARY_SIZE + (*b).requested);
        let after_len = (*b).size - CANARY_SIZE - (*b).requested;
        for i in 0..CANARY_SIZE {
            if *before.add(i) != DEBUG_CANARY {
                heap_fatal("guard canary overwritten");
            }
        }
        for i in 0..after_len {
            if *after.add(i) != DEBUG_CANARY {
                heap_fatal("guard canary overwritten");
            }
        }
    }
}

#[cfg(slop_malloc_debug)]
unsafe fn debug_poison(b: *mut Block) {
    // SAFETY: the payload area is `size` bytes.
    unsafe { ptr::write_bytes(block_payload(b), DEBUG_POISON, (*b).size) }
}

#[cfg(slop_malloc_debug)]
unsafe fn debug_poison_check(b: *mut Block) {
    // SAFETY: the payload area is `size` bytes.
    unsafe {
        let payload = block_payload(b);
        for i in 0..(*b).size {
            if *payload.add(i) != DEBUG_POISON {
                heap_fatal("write to freed memory");
            }
        }
    }
}

#[cfg(slop_malloc_debug)]
unsafe fn debug_check_free_blocks(arena: &Arena) {
    let mut b = arena.head;
    while !b.is_null() {
        // SAFETY: every block on the list is a valid header.
        unsafe {
            if (*b).free != 0 && (*b).user_size != 0 {
                debug_poison_check(b);
            }
            b = (*b).next;
        }
    }
}

fn sys_brk(address: usize) -> isize {
    // SAFETY: brk only moves the program break; the allocator owns everything above
    // the break it first observed.
    unsafe { syscall1(SYS_BRK, address) }
}

fn align_up(size: usize) -> Option<usize> {
    size.checked_add(ALIGNMENT - 1).map(|v| v & !(ALIGNMENT - 1))
}

/// Returns (aligned user bytes, payload area bytes) for a request of `size` bytes.
fn size_to_area(size: usize) -> Option<(usize, usize)> {
    let user = align_up(size)?;
    #[cfg(slop_malloc_debug)]
    let area = user.checked_add(2 * CANARY_SIZE)?;
    #[cfg(not(slop_malloc_debug))]
    let area = user;
    Some((user, area))
}

unsafe fn split_block(arena: &mut Arena, b: *mut Block, need: usize) {
    let Some(min) = need.checked_add(BLOCK_HEADER + ALIGNMENT) else {
        return;
    };
    // SAFETY: `b` is a valid block whose payload area is at least `need` bytes; the
    // remainder is large enough for a header plus one aligned unit.
    unsafe {
        if (*b).size < min {
            return;
        }
        let rest = b.cast::<u8>().add(BLOCK_HEADER + need).cast::<Block>();
        (*rest).magic = BLOCK_MAGIC;
        (*rest).size = (*b).size - need - BLOCK_HEADER;
        (*rest).next = (*b).next;
        (*rest).free = 1;
        #[cfg(slop_malloc_debug)]
        {
            (*rest).user_size = 0;
            (*rest).requested = 0;
        }
        (*b).size = need;
        (*b).next = rest;
        if arena.tail == b {
            arena.tail = rest;
        }
    }
}

unsafe fn extend_heap(arena: &mut Arena, area: usize) -> *mut Block {
    let current = sys_brk(0);
    if syscall_failed(current) {
        return ptr::null_mut();
    }
    let current = current as usize;
    if current & (ALIGNMENT - 1) != 0 {
        return ptr::null_mut();
    }
    let Some(mut chunk) = area.checked_add(BLOCK_HEADER) else {
        return ptr::null_mut();
    };
    if chunk < HEAP_CHUNK {
        chunk = HEAP_CHUNK;
    }
    let Some(rounded) = chunk.checked_add(PAGE_SIZE - 1) else {
        return ptr::null_mut();
    };
    let chunk = rounded & !(PAGE_SIZE - 1);
    if current > USER_ADDR_MAX || chunk > USER_ADDR_MAX - current {
        return ptr::null_mut();
    }
    let wanted = current + chunk;

    let newbrk = sys_brk(wanted);
    if syscall_failed(newbrk) {
        return ptr::null_mut();
    }
    let mut got = newbrk as usize;
    // A refused brk returns the old break: too small for the request.
    if got < current + BLOCK_HEADER + area {
        return ptr::null_mut();
    }
    if got > wanted {
        got = wanted;
    }

    let b = current as *mut Block;
    // SAFETY: the kernel just mapped [current, got) for this process, the address is
    // 16-byte aligned and the region is at least a header plus `area` bytes.
    unsafe {
        (*b).magic = BLOCK_MAGIC;
        (*b).size = got - current - BLOCK_HEADER;
        (*b).next = ptr::null_mut();
        (*b).free = 1;
        #[cfg(slop_malloc_debug)]
        {
            (*b).user_size = 0;
            (*b).requested = 0;
        }
        if arena.tail.is_null() {
            arena.head = b;
        } else {
            (*arena.tail).next = b;
        }
    }
    arena.tail = b;
    b
}

#[cfg(not(slop_malloc_debug))]
unsafe fn coalesce(arena: &mut Arena) {
    let mut b = arena.head;
    // SAFETY: every block on the list is a valid header; two list neighbours that
    // were split from the same chunk are adjacent in memory. Blocks from different
    // brk extensions are adjacent too, because the arena only ever grows upwards
    // from the break it observed.
    unsafe {
        while !b.is_null() && !(*b).next.is_null() {
            let next = (*b).next;
            let adjacent = block_payload(b).add((*b).size) == next.cast::<u8>();
            if (*b).free != 0 && (*next).free != 0 && adjacent {
                (*b).size += BLOCK_HEADER + (*next).size;
                (*b).next = (*next).next;
                if arena.tail == next {
                    arena.tail = b;
                }
            } else {
                b = next;
            }
        }
    }
}

unsafe fn take_block(b: *mut Block, _requested: usize, _user: usize) -> *mut u8 {
    #[cfg(slop_malloc_debug)]
    // SAFETY: `b` is a block being handed out; its area holds both canaries.
    unsafe {
        (*b).user_size = _user;
        (*b).requested = _requested;
        debug_canary_init(b);
        block_payload(b).add(CANARY_SIZE)
    }
    #[cfg(not(slop_malloc_debug))]
    // SAFETY: `b` is a valid block.
    unsafe {
        block_payload(b)
    }
}

/// Allocates `size` bytes aligned to [`ALIGNMENT`]. Returns null for `size == 0` and
/// when memory cannot be obtained.
///
/// # Safety
///
/// Must not be called re-entrantly (there is one thread and no signal handlers, so
/// ordinary code satisfies this).
pub unsafe fn malloc(size: usize) -> *mut u8 {
    if size == 0 {
        return ptr::null_mut();
    }
    let Some((user, area)) = size_to_area(size) else {
        return ptr::null_mut();
    };
    // SAFETY: single entry point holding the only arena reference; all blocks on the
    // list are valid headers.
    unsafe {
        let arena = arena();
        #[cfg(slop_malloc_debug)]
        debug_check_free_blocks(arena);

        let mut b = arena.head;
        while !b.is_null() {
            if (*b).free != 0 && (*b).size >= area {
                #[cfg(slop_malloc_debug)]
                if (*b).user_size != 0 {
                    debug_poison_check(b);
                }
                split_block(arena, b, area);
                (*b).free = 0;
                return take_block(b, size, user);
            }
            b = (*b).next;
        }

        let b = extend_heap(arena, area);
        if b.is_null() {
            return ptr::null_mut();
        }
        split_block(arena, b, area);
        (*b).free = 0;
        take_block(b, size, user)
    }
}

/// Releases a block obtained from [`malloc`], [`calloc`] or [`realloc`]. Null is a
/// no-op.
///
/// # Safety
///
/// `p` must be null or a live pointer returned by this allocator.
pub unsafe fn free(p: *mut u8) {
    if p.is_null() {
        return;
    }
    // SAFETY: the caller passes a pointer this allocator returned, so a header
    // precedes it.
    unsafe {
        let arena = arena();
        #[cfg(slop_malloc_debug)]
        debug_check_free_blocks(arena);

        let b = block_from_user(p);
        if (*b).magic != BLOCK_MAGIC {
            #[cfg(slop_malloc_debug)]
            heap_fatal("invalid free");
            // Undefined behaviour by the caller; stay silent like a normal free().
            #[cfg(not(slop_malloc_debug))]
            return;
        }
        #[cfg(slop_malloc_debug)]
        {
            if (*b).free != 0 {
                heap_fatal("double free");
            }
            debug_canary_check(b);
            debug_poison(b);
        }
        (*b).free = 1;
        #[cfg(not(slop_malloc_debug))]
        coalesce(arena);
    }
}

/// Allocates zeroed memory for `nmemb` elements of `size` bytes. Returns null if the
/// product overflows, is zero, or memory cannot be obtained.
///
/// # Safety
///
/// As for [`malloc`].
pub unsafe fn calloc(nmemb: usize, size: usize) -> *mut u8 {
    let Some(total) = nmemb.checked_mul(size) else {
        return ptr::null_mut();
    };
    // SAFETY: malloc returns either null or `total` writable bytes.
    unsafe {
        let p = malloc(total);
        if !p.is_null() {
            ptr::write_bytes(p, 0, total);
        }
        p
    }
}

/// Resizes a block, keeping its contents up to the smaller of the old and new sizes.
/// `realloc(null, n)` is `malloc(n)`; `realloc(p, 0)` frees `p` and returns null.
/// Returns null and leaves the block untouched when memory cannot be obtained.
///
/// # Safety
///
/// `p` must be null or a live pointer returned by this allocator.
pub unsafe fn realloc(p: *mut u8, size: usize) -> *mut u8 {
    // SAFETY: the caller passes null or a pointer this allocator returned.
    unsafe {
        if p.is_null() {
            return malloc(size);
        }
        if size == 0 {
            free(p);
            return ptr::null_mut();
        }
        let Some((_user, area)) = size_to_area(size) else {
            return ptr::null_mut();
        };

        let old_user;
        {
            let arena = arena();
            let b = block_from_user(p);
            if (*b).magic != BLOCK_MAGIC {
                #[cfg(slop_malloc_debug)]
                heap_fatal("invalid realloc");
                #[cfg(not(slop_malloc_debug))]
                return ptr::null_mut();
            }
            #[cfg(slop_malloc_debug)]
            {
                debug_check_free_blocks(arena);
                if (*b).free != 0 {
                    heap_fatal("realloc of freed memory");
                }
                debug_canary_check(b);
                old_user = (*b).requested;
            }
            #[cfg(not(slop_malloc_debug))]
            {
                old_user = (*b).size;
            }

            if (*b).size >= area {
                split_block(arena, b, area);
                #[cfg(slop_malloc_debug)]
                {
                    (*b).user_size = _user;
                    (*b).requested = size;
                    debug_canary_init(b);
                }
                return p;
            }

            let next = (*b).next;
            if !next.is_null()
                && (*next).free != 0
                && block_payload(b).add((*b).size) == next.cast::<u8>()
                && (*next)
                    .size
                    .checked_add(BLOCK_HEADER)
                    .and_then(|v| v.checked_add((*b).size))
                    .is_some_and(|total| total >= area)
            {
                #[cfg(slop_malloc_debug)]
                if (*next).user_size != 0 {
                    debug_poison_check(next);
                }
                (*b).size += BLOCK_HEADER + (*next).size;
                (*b).next = (*next).next;
                if arena.tail == next {
                    arena.tail = b;
                }
                split_block(arena, b, area);
                #[cfg(slop_malloc_debug)]
                {
                    (*b).user_size = _user;
                    (*b).requested = size;
                    debug_canary_init(b);
                }
                return p;
            }
        }

        let replacement = malloc(size);
        if replacement.is_null() {
            return ptr::null_mut();
        }
        ptr::copy_nonoverlapping(p, replacement, old_user.min(size));
        free(p);
        replacement
    }
}

/// The global allocator behind `alloc`. Alignments above [`ALIGNMENT`] are served by
/// over-allocating and remembering the original pointer just below the aligned one.
pub struct SlopAlloc;

unsafe fn alloc_over_aligned(layout: Layout) -> *mut u8 {
    let slot = core::mem::size_of::<*mut u8>();
    let Some(total) = layout
        .size()
        .checked_add(layout.align())
        .and_then(|v| v.checked_add(slot))
    else {
        return ptr::null_mut();
    };
    // SAFETY: `total` leaves room for the pointer slot and the alignment padding in
    // front of `layout.size()` usable bytes.
    unsafe {
        let raw = malloc(total);
        if raw.is_null() {
            return raw;
        }
        let start = raw as usize + slot;
        let aligned = (start + layout.align() - 1) & !(layout.align() - 1);
        let aligned = raw.add(aligned - raw as usize);
        aligned.cast::<*mut u8>().sub(1).write_unaligned(raw);
        aligned
    }
}

// SAFETY: malloc/free/realloc implement the contract (unique, aligned, non-overlapping
// blocks); allocation failure is reported as null.
unsafe impl GlobalAlloc for SlopAlloc {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        // SAFETY: forwarded contract.
        unsafe {
            if layout.align() <= ALIGNMENT {
                malloc(layout.size())
            } else {
                alloc_over_aligned(layout)
            }
        }
    }

    unsafe fn dealloc(&self, p: *mut u8, layout: Layout) {
        // SAFETY: `p` came from `alloc` with the same layout.
        unsafe {
            if layout.align() <= ALIGNMENT {
                free(p)
            } else {
                free(p.cast::<*mut u8>().sub(1).read_unaligned())
            }
        }
    }

    unsafe fn realloc(&self, p: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        // SAFETY: `p` came from `alloc` with `layout`; `new_size` is non-zero.
        unsafe {
            if layout.align() <= ALIGNMENT {
                return realloc(p, new_size);
            }
            let Ok(new_layout) = Layout::from_size_align(new_size, layout.align()) else {
                return ptr::null_mut();
            };
            let replacement = alloc_over_aligned(new_layout);
            if !replacement.is_null() {
                ptr::copy_nonoverlapping(p, replacement, layout.size().min(new_size));
                self.dealloc(p, layout);
            }
            replacement
        }
    }
}

#[global_allocator]
static ALLOCATOR: SlopAlloc = SlopAlloc;
