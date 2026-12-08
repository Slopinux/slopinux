//! Rust interface to the C sloplibc (D-065).
//!
//! Rust programs in Slopinux start in sloplibc's `_start` and use the C library for
//! system calls, memory and files: this crate declares the C functions they use
//! (`ffi`), puts a global allocator over `malloc`/`free` (`heap`), defines the panic
//! handler (`rt`), and offers byte-oriented output (`io`) and the program entry point
//! (`entry!`, `args`). Only `core` and `alloc` are used, never `std` or a crate.
//!
//! Every program links this crate and `libsloplibc.a`; the ELF audit checks the result
//! like any C program (ARCHITECTURE.md §4.1).

#![no_std]

pub mod args;
pub mod ffi;
pub mod heap;
pub mod io;
pub mod net;
pub mod rt;

pub use io::Errno;

/// Defines the C `main` that sloplibc's startup code calls, and runs `$main` with the
/// program's arguments. `$main` is a `fn(sloplibc::args::Args) -> i32`; its value is
/// the exit status (sloplibc's `exit` then runs, as for a C program).
#[macro_export]
macro_rules! entry {
    ($main:path) => {
        /// The C entry point, called once by sloplibc's startup code.
        ///
        /// # Safety
        ///
        /// `argv` holds `argc` pointers to NUL-terminated strings that live as long
        /// as the process, as the kernel provides them.
        #[no_mangle]
        pub unsafe extern "C" fn main(
            argc: $crate::ffi::c_int,
            argv: *const *const u8,
            _envp: *const *const u8,
        ) -> $crate::ffi::c_int {
            let program: fn($crate::args::Args) -> i32 = $main;
            // SAFETY: sloplibc's `_start` passes the argument vector the kernel put on
            // the initial stack: `argc` pointers to NUL-terminated strings, then NULL.
            let args = unsafe { $crate::args::Args::from_raw(argc, argv) };
            program(args)
        }
    };
}
