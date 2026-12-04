//! Terminal attributes and foreground process groups through `ioctl(2)` (termios(3),
//! ioctl_tty(2); D-030).

use core::mem::{offset_of, size_of, MaybeUninit};

use crate::arch::{syscall3, SYS_IOCTL};
use crate::errno::{check, Errno, Result};
use crate::fd::Fd;
use crate::process::Pid;

// x86_64 Linux tty ioctl requests.
const TCGETS: usize = 0x5401;
const TCSETS: usize = 0x5402;
const TCSETSW: usize = 0x5403;
const TCSETSF: usize = 0x5404;
const TIOCGPGRP: usize = 0x540F;
const TIOCSPGRP: usize = 0x5410;
const TIOCGWINSZ: usize = 0x5413;
const TIOCSWINSZ: usize = 0x5414;

/// Number of control characters in the kernel's `struct termios`.
pub const NCCS: usize = 19;

/// The x86_64 Linux kernel `struct termios` read and written by the `TCGETS` and
/// `TCSETS` ioctls (36 bytes). Slopinux defines no separate user-space layout. Flag
/// constants are added as components need them.
#[repr(C)]
#[derive(Copy, Clone, PartialEq, Eq, Debug)]
pub struct Termios {
    pub c_iflag: u32,
    pub c_oflag: u32,
    pub c_cflag: u32,
    pub c_lflag: u32,
    pub c_line: u8,
    pub c_cc: [u8; NCCS],
}

const _: () = assert!(size_of::<Termios>() == 36);
const _: () = assert!(offset_of!(Termios, c_cc) == 17);

// tcsetattr() actions.
pub const TCSANOW: i32 = 0;
pub const TCSADRAIN: i32 = 1;
pub const TCSAFLUSH: i32 = 2;

// Input mode flags (`c_iflag`).
pub const IXON: u32 = 0o002000;

// Local mode flags (`c_lflag`).
pub const ISIG: u32 = 0o000001;
pub const ICANON: u32 = 0o000002;
pub const ECHO: u32 = 0o000010;
pub const ECHONL: u32 = 0o000100;
pub const TOSTOP: u32 = 0o000400;
pub const IEXTEN: u32 = 0o100000;

// `c_cc` indices used in noncanonical mode: the read timeout in tenths of a second
// and the minimum number of bytes a read waits for.
pub const VTIME: usize = 5;
pub const VMIN: usize = 6;

/// The window size of a terminal (`struct winsize`, ioctl_tty(2)): rows, columns and
/// the size in pixels, which most terminals leave at 0.
#[repr(C)]
#[derive(Copy, Clone, PartialEq, Eq, Debug, Default)]
pub struct Winsize {
    pub ws_row: u16,
    pub ws_col: u16,
    pub ws_xpixel: u16,
    pub ws_ypixel: u16,
}

const _: () = assert!(size_of::<Winsize>() == 8);

/// Reads the terminal attributes of `fd`. Fails with `ENOTTY` if `fd` is not a
/// terminal.
pub fn tcgetattr(fd: Fd) -> Result<Termios> {
    let mut termios = MaybeUninit::<Termios>::zeroed();
    // SAFETY: the kernel fills the 36-byte structure on success.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, TCGETS, termios.as_mut_ptr() as usize) })?;
    // SAFETY: zero-initialised, then filled; every bit pattern is a valid Termios.
    Ok(unsafe { termios.assume_init() })
}

/// Sets the terminal attributes of `fd`. `action` is `TCSANOW`, `TCSADRAIN` or
/// `TCSAFLUSH`; anything else fails with `EINVAL`.
pub fn tcsetattr(fd: Fd, action: i32, termios: &Termios) -> Result<()> {
    let request = match action {
        TCSANOW => TCSETS,
        TCSADRAIN => TCSETSW,
        TCSAFLUSH => TCSETSF,
        _ => return Err(Errno::EINVAL),
    };
    // SAFETY: the kernel reads the 36-byte structure.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, request, termios as *const Termios as usize) })
        .map(|_| ())
}

/// The foreground process group of the terminal `fd`.
pub fn tcgetpgrp(fd: Fd) -> Result<Pid> {
    let mut pgrp: i32 = 0;
    // SAFETY: the kernel writes one int.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, TIOCGPGRP, &mut pgrp as *mut i32 as usize) })?;
    Ok(pgrp)
}

/// Makes `pgrp` the foreground process group of the terminal `fd`.
pub fn tcsetpgrp(fd: Fd, pgrp: Pid) -> Result<()> {
    // SAFETY: the kernel reads one int.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, TIOCSPGRP, &pgrp as *const i32 as usize) })
        .map(|_| ())
}

/// The window size of the terminal `fd` (`TIOCGWINSZ`). A terminal whose size was
/// never set (a serial console, a new pseudo-terminal) reports 0 rows and columns.
pub fn tcgetwinsize(fd: Fd) -> Result<Winsize> {
    let mut size = Winsize::default();
    // SAFETY: the kernel writes the 8-byte structure.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, TIOCGWINSZ, &mut size as *mut Winsize as usize) })?;
    Ok(size)
}

/// Sets the window size of the terminal `fd` (`TIOCSWINSZ`); the kernel sends
/// SIGWINCH to its foreground process group when the size changes.
pub fn tcsetwinsize(fd: Fd, size: &Winsize) -> Result<()> {
    // SAFETY: the kernel reads the 8-byte structure.
    check(unsafe { syscall3(SYS_IOCTL, fd as usize, TIOCSWINSZ, size as *const Winsize as usize) })
        .map(|_| ())
}

/// True when `fd` refers to a terminal.
pub fn isatty(fd: Fd) -> bool {
    tcgetattr(fd).is_ok()
}
