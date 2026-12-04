//! Process start and end: the Rust half of `_start`, `exit`/`atexit`, `abort` and the
//! panic handler (D-016, D-033).

use core::fmt::{self, Write};
use core::panic::PanicInfo;

use crate::arch::{
    syscall0, syscall1, syscall3, syscall4, SYS_EXIT_GROUP, SYS_GETPID, SYS_GETTID,
    SYS_RT_SIGACTION, SYS_RT_SIGPROCMASK, SYS_TGKILL,
};
use crate::global::Global;

extern "Rust" {
    /// Defined in the program by [`crate::entry!`].
    fn slop_main() -> i32;
}

/// Called by `_start` with the values the kernel left on the initial stack. Records
/// the arguments, environment and auxiliary vector, then runs the program's `main`.
///
/// Returning from `main` is the same as calling [`exit`] with its value: the `atexit`
/// handlers run and the streams are flushed.
pub(crate) unsafe extern "C" fn start_main(
    argc: isize,
    argv: *const *const u8,
    envp: *const *const u8,
) -> ! {
    // SAFETY: `_start` passes the kernel's argc/argv/envp unchanged, and nothing has
    // run before this point.
    unsafe { crate::env::init(argc, argv, envp) };
    // SAFETY: every Slopinux program defines slop_main through `entry!`.
    let status = unsafe { slop_main() };
    exit(status)
}

/// At least 32 registrations must be supported (C17 7.22.4.2); Slopinux keeps the
/// same limit.
pub const ATEXIT_MAX: usize = 32;

struct ExitHandlers {
    handlers: [Option<fn()>; ATEXIT_MAX],
    count: usize,
}

static EXIT_HANDLERS: Global<ExitHandlers> = Global::new(ExitHandlers {
    handlers: [None; ATEXIT_MAX],
    count: 0,
});

/// Registers `handler` to run at [`exit`]. Fails with `ENOMEM` when the table is full.
pub fn atexit(handler: fn()) -> crate::errno::Result<()> {
    EXIT_HANDLERS.with(|table| {
        if table.count >= ATEXIT_MAX {
            return Err(crate::errno::Errno::ENOMEM);
        }
        table.handlers[table.count] = Some(handler);
        table.count += 1;
        Ok(())
    })
}

/// Ends the process normally: runs the `atexit` handlers in reverse order of
/// registration, flushes every open stream, then exits with `status`.
///
/// Each handler is removed before it runs, so a handler that registers another, or
/// calls `exit` itself, never repeats one.
pub fn exit(status: i32) -> ! {
    loop {
        let next = EXIT_HANDLERS.with(|table| {
            if table.count == 0 {
                None
            } else {
                table.count -= 1;
                table.handlers[table.count].take()
            }
        });
        match next {
            Some(handler) => handler(),
            None => break,
        }
    }
    crate::io::flush_all_at_exit();
    _exit(status)
}

/// Terminates the process immediately, without running handlers or flushing streams.
pub fn _exit(status: i32) -> ! {
    loop {
        // SAFETY: exit_group takes one integer and does not return.
        unsafe { syscall1(SYS_EXIT_GROUP, status as usize) };
    }
}

// Kernel ABI for rt_sigprocmask(2) and rt_sigaction(2) on x86_64 (D-006).
const SIGABRT: usize = 6;
const SIG_UNBLOCK: usize = 1;
const SIGSET_SIZE: usize = 8;

#[repr(C)]
struct KernelSigaction {
    handler: usize, // 0 is SIG_DFL
    flags: usize,
    restorer: usize,
    mask: usize,
}

fn raise_abort() {
    // SAFETY: gettid/getpid take no arguments; tgkill only signals this thread.
    unsafe {
        let tid = syscall0(SYS_GETTID) as usize;
        let pid = syscall0(SYS_GETPID) as usize;
        syscall3(SYS_TGKILL, pid, tid, SIGABRT);
    }
}

/// Ends the process with SIGABRT, even if SIGABRT is blocked, ignored or caught by a
/// handler that returns. Streams are not flushed. A process the signal cannot kill
/// (PID 1 ignores default-action signals) exits with status 127 instead, which a
/// parent can tell apart from a death by SIGABRT.
pub fn abort() -> ! {
    let set: usize = 1 << (SIGABRT - 1);
    let default = KernelSigaction { handler: 0, flags: 0, restorer: 0, mask: 0 };

    // SAFETY: both structures live on this stack frame for the duration of the calls
    // and have the kernel's layout.
    unsafe {
        syscall4(SYS_RT_SIGPROCMASK, SIG_UNBLOCK, &set as *const usize as usize, 0, SIGSET_SIZE);
    }
    raise_abort();

    // Still here: the signal was ignored or a handler returned. Restore the default
    // action and try again.
    // SAFETY: as above.
    unsafe {
        syscall4(
            SYS_RT_SIGACTION,
            SIGABRT,
            &default as *const KernelSigaction as usize,
            0,
            SIGSET_SIZE,
        );
    }
    raise_abort();

    _exit(127)
}

/// Collects a panic message in a fixed buffer and writes it to descriptor 2 directly:
/// no allocation and no buffered stream, because either may be what failed.
struct PanicWriter {
    buf: [u8; 512],
    len: usize,
}

impl PanicWriter {
    fn flush(&mut self) {
        let _ = crate::fd::write_all(2, &self.buf[..self.len]);
        self.len = 0;
    }
}

impl Write for PanicWriter {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        for &byte in s.as_bytes() {
            if self.len == self.buf.len() {
                self.flush();
            }
            self.buf[self.len] = byte;
            self.len += 1;
        }
        Ok(())
    }
}

static PANICKING: Global<bool> = Global::new(false);

/// A panic is a bug or an exhausted heap. The process reports where it happened on
/// standard error and aborts; nothing is unwound (`panic = "abort"`).
#[panic_handler]
fn panic(info: &PanicInfo<'_>) -> ! {
    // A panic while formatting the first one must not loop. Its report names only
    // the location: formatting a file name and numbers cannot panic again. (The first
    // message is lost with the buffer it was being formatted into.)
    let nested = PANICKING.try_with(|flag| core::mem::replace(flag, true)).unwrap_or(true);
    let mut out = PanicWriter { buf: [0; 512], len: 0 };
    let _ = out.write_str(if nested { "sloplibc: panic while panicking" } else { "sloplibc: panic" });
    if let Some(location) = info.location() {
        let _ = write!(out, " at {}:{}:{}", location.file(), location.line(), location.column());
    }
    if nested {
        let _ = out.write_str("\n");
    } else {
        let _ = writeln!(out, ": {}", info.message());
    }
    out.flush();
    abort()
}

/// The toolchain's prebuilt `core` and `alloc` are compiled for unwinding, so their
/// unwind tables name a personality routine. Slopinux programs never unwind (a panic
/// aborts above, and nothing else raises an exception), so the routine exists only to
/// satisfy that reference. If it were ever reached, the process would abort.
#[no_mangle]
extern "C" fn rust_eh_personality() -> ! {
    abort()
}

/// For the same reason, the landing pads of the prebuilt `alloc` (`format!`, for
/// one) end in a call to the unwinder's `_Unwind_Resume`. A landing pad only runs
/// while a panic unwinds, which never happens here, so this is never reached either.
// The name is fixed by the unwinder ABI that the prebuilt code calls.
#[allow(non_snake_case)]
#[no_mangle]
extern "C" fn _Unwind_Resume(_exception: *mut core::ffi::c_void) -> ! {
    abort()
}
