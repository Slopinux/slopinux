//! Memory helpers the compiler emits calls to: `memcpy`, `memmove`, `memset`,
//! `memcmp`, `bcmp` and `strlen`.
//!
//! rustc and LLVM assume these symbols exist. On a hosted target the C library provides
//! them; Slopinux has none, so they are provided here (AGENTS.md §3) and the ELF audit
//! checks that no binary takes them from anywhere else.
//!
//! They are written with the x86 string instructions rather than as Rust loops: LLVM
//! recognises a byte-copy loop and replaces it with a call to `memcpy`, which inside
//! `memcpy` itself would recurse forever. The direction flag is clear on entry to
//! every function (x86_64 SysV ABI), and `memmove` restores it.

use core::arch::asm;
use core::ffi::{c_char, c_void};

/// Copies `n` bytes from `src` to `dest`. The regions must not overlap.
///
/// # Safety
///
/// `src` must be readable and `dest` writable for `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn memcpy(dest: *mut c_void, src: *const c_void, n: usize) -> *mut c_void {
    // SAFETY: the caller guarantees both regions; `rep movsb` copies rcx bytes from
    // [rsi] to [rdi] going upwards.
    unsafe {
        asm!(
            "rep movsb",
            inout("rcx") n => _,
            inout("rdi") dest => _,
            inout("rsi") src => _,
            options(nostack, preserves_flags),
        );
    }
    dest
}

/// Copies `n` bytes from `src` to `dest`; the regions may overlap.
///
/// # Safety
///
/// `src` must be readable and `dest` writable for `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn memmove(dest: *mut c_void, src: *const c_void, n: usize) -> *mut c_void {
    let d = dest as usize;
    let s = src as usize;
    // Copying upwards is safe unless dest starts inside the source region.
    if d <= s || d - s >= n {
        // SAFETY: as in memcpy; an upward copy never overwrites unread source bytes
        // in this case.
        unsafe {
            asm!(
                "rep movsb",
                inout("rcx") n => _,
                inout("rdi") dest => _,
                inout("rsi") src => _,
                options(nostack, preserves_flags),
            );
        }
    } else {
        // SAFETY: n > 0 here (d - s < n), so the last-byte pointers are in bounds.
        // The copy runs downwards with the direction flag set, then the flag is
        // cleared again as the ABI requires.
        unsafe {
            asm!(
                "std",
                "rep movsb",
                "cld",
                inout("rcx") n => _,
                inout("rdi") dest.cast::<u8>().add(n - 1) => _,
                inout("rsi") src.cast::<u8>().add(n - 1) => _,
                options(nostack),
            );
        }
    }
    dest
}

/// Fills `n` bytes at `dest` with the low byte of `c`.
///
/// # Safety
///
/// `dest` must be writable for `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn memset(dest: *mut c_void, c: i32, n: usize) -> *mut c_void {
    // SAFETY: the caller guarantees the region; `rep stosb` stores al rcx times.
    unsafe {
        asm!(
            "rep stosb",
            inout("rcx") n => _,
            inout("rdi") dest => _,
            in("al") c as u8,
            options(nostack, preserves_flags),
        );
    }
    dest
}

/// Compares `n` bytes as unsigned values. Returns a negative, zero or positive value.
///
/// # Safety
///
/// Both pointers must be readable for `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn memcmp(a: *const c_void, b: *const c_void, n: usize) -> i32 {
    if n == 0 {
        return 0;
    }
    let mut pa = a.cast::<u8>();
    let mut pb = b.cast::<u8>();
    let equal: u8;
    // SAFETY: the caller guarantees both regions. `repe cmpsb` stops after the first
    // differing byte pair or when rcx reaches zero; ZF then says whether the last
    // pair compared equal.
    unsafe {
        asm!(
            "repe cmpsb",
            "sete {equal}",
            equal = out(reg_byte) equal,
            inout("rcx") n => _,
            inout("rsi") pa,
            inout("rdi") pb,
            options(nostack, readonly),
        );
    }
    if equal != 0 {
        return 0;
    }
    // SAFETY: at least one pair was compared (n > 0), so the previous bytes exist.
    unsafe { i32::from(*pa.sub(1)) - i32::from(*pb.sub(1)) }
}

/// Like `memcmp`, but only zero / non-zero is meaningful.
///
/// # Safety
///
/// Both pointers must be readable for `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn bcmp(a: *const c_void, b: *const c_void, n: usize) -> i32 {
    // SAFETY: same contract as memcmp.
    unsafe { memcmp(a, b, n) }
}

/// Length of the NUL-terminated string at `s`, not counting the NUL.
///
/// # Safety
///
/// `s` must point to a readable NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn strlen(s: *const c_char) -> usize {
    let left: usize;
    // SAFETY: the caller guarantees a terminator. `repne scasb` compares al (0) with
    // each byte, decrementing rcx once per byte including the terminator.
    unsafe {
        asm!(
            "repne scasb",
            inout("rcx") usize::MAX => left,
            inout("rdi") s => _,
            in("al") 0u8,
            options(nostack, readonly),
        );
    }
    usize::MAX - left - 1
}
