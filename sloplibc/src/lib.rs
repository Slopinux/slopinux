//! sloplibc: the Slopinux runtime library.
//!
//! Every Slopinux program is a static, freestanding x86_64 ELF. This crate is the only
//! thing between a program and the Linux syscall ABI: it provides the process entry
//! point, the raw syscall layer, the heap behind `alloc`, and safe wrappers for files,
//! processes, signals, sockets, terminals and time. Only the toolchain's `core` and
//! `alloc` crates are used (AGENTS.md §3, D-040).
//!
//! Conventions shared by every module:
//!
//! - Fallible functions return [`Result<T>`], whose error is an [`Errno`] holding the
//!   kernel's errno value. There is no global `errno`.
//! - Strings that cross the kernel boundary (paths, names, arguments) are byte slices
//!   (`&[u8]`), never `str`: the kernel does not promise UTF-8. A wrapper copies the
//!   slice into a NUL-terminated buffer; a slice containing a NUL byte is `EINVAL` and
//!   one of `PATH_MAX` bytes or more is `ENAMETOOLONG`.
//! - File descriptors are plain [`fd::Fd`] integers. Ownership types would get in the
//!   way of the descriptor juggling that an init system and a shell exist to do.
//! - Slopinux processes are single-threaded and install no asynchronous signal
//!   handlers (signals are read through `signalfd`, D-019/D-030). Process-wide state
//!   lives in [`global::Global`] cells, which rely on exactly that.
//! - A panic (including an arithmetic overflow, an out-of-range index or a failed
//!   allocation) prints one line to standard error and ends the process with SIGABRT.
//!
//! A program declares its entry point with [`entry!`]:
//!
//! ```ignore
//! #![no_std]
//! #![no_main]
//! use sloplibc::println;
//!
//! sloplibc::entry!(main);
//!
//! fn main() -> i32 {
//!     println!("hello");
//!     0
//! }
//! ```

#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

extern crate alloc;

pub mod arch;
pub mod bytes;
pub mod cstr;
pub mod ctype;
pub mod env;
pub mod errno;
pub mod fd;
pub mod fs;
pub mod global;
pub mod heap;
pub mod io;
pub mod math;
pub mod mem;
pub mod poll;
pub mod printf;
pub mod process;
pub mod rt;
pub mod signal;
pub mod socket;
pub mod sys;
pub mod termios;
pub mod time;

pub use errno::{Errno, Result};

/// Declares the program's `main`. The function must have the signature
/// `fn() -> i32`; its return value is the exit status, and returning runs the
/// `atexit` handlers and flushes the standard streams exactly as [`rt::exit`] does.
#[macro_export]
macro_rules! entry {
    ($main:path) => {
        #[no_mangle]
        fn slop_main() -> i32 {
            let main: fn() -> i32 = $main;
            main()
        }
    };
}

/// Formats to standard output (line buffered). Write errors are not reported here;
/// they set the stream's error indicator, which `io::stdout().error()` reads.
#[macro_export]
macro_rules! print {
    ($($arg:tt)*) => {
        $crate::io::print_stdout(::core::format_args!($($arg)*))
    };
}

/// [`print!`] followed by a newline.
#[macro_export]
macro_rules! println {
    () => {
        $crate::io::print_stdout(::core::format_args!("\n"))
    };
    ($($arg:tt)*) => {
        $crate::io::print_stdout(::core::format_args!("{}\n", ::core::format_args!($($arg)*)))
    };
}

/// Formats to standard error (unbuffered: one `write` per call).
#[macro_export]
macro_rules! eprint {
    ($($arg:tt)*) => {
        $crate::io::print_stderr(::core::format_args!($($arg)*))
    };
}

/// [`eprint!`] followed by a newline, still in a single `write`.
#[macro_export]
macro_rules! eprintln {
    () => {
        $crate::io::print_stderr(::core::format_args!("\n"))
    };
    ($($arg:tt)*) => {
        $crate::io::print_stderr(::core::format_args!("{}\n", ::core::format_args!($($arg)*)))
    };
}
