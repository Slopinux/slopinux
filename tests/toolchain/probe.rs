//! Freestanding toolchain probe (ROADMAP Stage 0 #4, D-009, D-045).
//!
//! A regression check for the production compiler and linker flags: a program with its
//! own entry point, its own panic handler and its own memory helper, that uses nothing
//! but `core` (no sloplibc, no `alloc`). `make toolchain-check` builds it with the
//! production flags, runs the ELF audit on it and runs it.
//!
//! What a pass proves:
//!
//! - the linker adds no startup object: the entry point is the `_start` below;
//! - the compiler's call to `memcpy` is satisfied by this file and by nothing in the
//!   toolchain (built with `--cfg probe_without_helpers` the program must not link, or
//!   must fail the audit; `scripts/tests/elf-audit-test.sh` checks that);
//! - initialised data, zero-initialised data and constants are placed and addressed
//!   correctly by a static, non-relocatable link.
//!
//! Two more configurations exist only for the audit's self-test: with
//! `--cfg probe_long_section` the helper lives in a section whose name is long enough
//! for GNU ld to print its map entry on two lines (the audit must still attribute it);
//! with `--cfg probe_local_helper` the program also contains a file-local symbol named
//! `strlen`, which the linker map never lists (the audit must reject it).
//!
//! This is a build-time test fixture, not a Slopinux runtime component.

#![no_std]
#![no_main]

use core::arch::{asm, global_asm};
use core::hint::black_box;
use core::panic::PanicInfo;
use core::sync::atomic::{AtomicU32, Ordering};

// The kernel enters here with rsp -> [argc][argv...][NULL][envp...][NULL][auxv...]
// (x86_64 SysV ABI, "Initial Stack and Register State"). The value `probe_main`
// returns is the exit status.
global_asm!(
    ".section .text._start,\"ax\",@progbits",
    ".globl _start",
    ".type _start, @function",
    "_start:",
    "xor ebp, ebp",       // mark the innermost stack frame
    "mov rdi, [rsp]",     // argc
    "lea rsi, [rsp + 8]", // argv
    "and rsp, -16",       // SysV: 16-byte alignment before a call
    "call {main}",
    "mov edi, eax",       // exit status
    "mov eax, 60",        // x86_64 SYS_exit
    "syscall",
    "hlt",                // unreachable
    ".size _start, . - _start",
    main = sym probe_main,
);

// A file-local definition of a compiler helper, placed in the entry point's section so
// that the linker keeps it.
#[cfg(probe_local_helper)]
global_asm!(
    ".section .text._start,\"ax\",@progbits",
    "strlen:",
    "xor eax, eax",
    "ret",
);

const SYS_WRITE: usize = 1;
const SYS_EXIT: usize = 60;

const BANNER: &[u8] = b"slopinux toolchain probe: ok\n";

const DATA_MARK: u32 = 0x534c_4f50; // "SLOP"

/// Initialised data: the linker must give `.data` file contents. (A writable segment
/// without any is also what the x86_64 emulator of the development container refuses
/// to load.)
static IN_DATA: AtomicU32 = AtomicU32::new(DATA_MARK);

/// Zero-initialised data, in `.bss`.
static IN_BSS: AtomicU32 = AtomicU32::new(0);

/// The raw `write` system call: number in `rax`, arguments in `rdi rsi rdx`; the
/// kernel clobbers `rcx` and `r11` and returns the byte count or a negative errno.
fn sys_write(fd: usize, buf: &[u8]) -> isize {
    let ret: isize;
    // SAFETY: `buf` is a valid slice for the duration of the call, and write(2) only
    // reads from it.
    unsafe {
        asm!(
            "syscall",
            inlateout("rax") SYS_WRITE => ret,
            in("rdi") fd,
            in("rsi") buf.as_ptr(),
            in("rdx") buf.len(),
            lateout("rcx") _,
            lateout("r11") _,
            options(nostack),
        );
    }
    ret
}

fn sys_exit(status: usize) -> ! {
    loop {
        // SAFETY: exit takes one integer and does not return.
        unsafe {
            asm!(
                "syscall",
                in("rax") SYS_EXIT,
                in("rdi") status,
                lateout("rcx") _,
                lateout("r11") _,
                options(nostack),
            );
        }
    }
}

/// The compiler turns a copy of unknown length into a call to `memcpy` and expects
/// somebody to define it. Slopinux always does that itself (AGENTS.md §3), here with
/// the x86 string instruction: a byte loop would be recognised by the optimiser and
/// replaced with a call to `memcpy`, which is this function.
///
/// # Safety
///
/// `src` must be readable and `dest` writable for `n` bytes, and the regions must not
/// overlap.
#[cfg(not(probe_without_helpers))]
#[cfg_attr(probe_long_section, link_section = ".text.slopinux_probe_long_section_memcpy")]
#[no_mangle]
pub unsafe extern "C" fn memcpy(
    dest: *mut core::ffi::c_void,
    src: *const core::ffi::c_void,
    n: usize,
) -> *mut core::ffi::c_void {
    // SAFETY: the caller guarantees both regions; `rep movsb` copies rcx bytes from
    // [rsi] to [rdi] going upwards (the direction flag is clear on entry, per the ABI).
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

/// Returns the exit status: 0, or a small number that says which step failed.
extern "C" fn probe_main(argc: isize, argv: *const *const u8) -> i32 {
    // The entry code must hand over what the kernel put on the stack: a program name
    // and a null pointer after the last argument.
    let Ok(count) = usize::try_from(argc) else {
        return 2;
    };
    if count == 0 || argv.is_null() {
        return 2;
    }
    // SAFETY: the kernel provides `argc` argument pointers followed by a null one.
    let (first, last) = unsafe { (*argv, *argv.add(count)) };
    if first.is_null() || !last.is_null() {
        return 2;
    }

    // Initialised and zero-initialised data hold their values and can be written.
    if black_box(&IN_DATA).load(Ordering::Relaxed) != DATA_MARK {
        return 3;
    }
    if black_box(&IN_BSS).swap(DATA_MARK, Ordering::Relaxed) != 0 {
        return 4;
    }
    if black_box(&IN_BSS).load(Ordering::Relaxed) != DATA_MARK {
        return 4;
    }

    // A copy whose length the optimiser cannot see, so that it becomes a real call to
    // `memcpy`.
    let mut copy = [0u8; 64];
    let len = black_box(BANNER.len());
    if len > copy.len() {
        return 5;
    }
    // SAFETY: `len` is at most the size of both buffers, and they do not overlap.
    unsafe { core::ptr::copy_nonoverlapping(BANNER.as_ptr(), copy.as_mut_ptr(), len) };
    // Compared byte by byte on purpose: comparing the slices would be a call to
    // `bcmp`, a second helper.
    let mut difference = 0u8;
    for (copied, expected) in copy.iter().zip(BANNER) {
        difference |= copied ^ expected;
    }
    if difference != 0 {
        return 5;
    }

    let written = sys_write(1, &copy[..len]);
    if usize::try_from(written) != Ok(len) {
        return 1;
    }
    0
}

/// Nothing in the probe is expected to panic. If it does, the exit status says so.
#[panic_handler]
fn panic(_info: &PanicInfo<'_>) -> ! {
    sys_exit(101)
}

/// The toolchain's prebuilt `core` is compiled for unwinding, so its unwind tables
/// name a personality routine (the link line asks for it with `--undefined`). Nothing
/// here unwinds: `panic = "abort"`.
#[no_mangle]
extern "C" fn rust_eh_personality() -> ! {
    sys_exit(102)
}
