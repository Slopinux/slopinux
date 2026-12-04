//! Error numbers: the x86_64 Linux values (errno(3), the kernel's generic errno
//! lists; D-006). More arrive with the functions that need them.

use core::fmt;

/// A kernel error number. Displays as the usual `strerror` text, or as the decimal
/// value for a number this table does not list yet.
#[derive(Copy, Clone, PartialEq, Eq, Hash)]
pub struct Errno(pub i32);

/// The result type of every fallible sloplibc function.
pub type Result<T> = core::result::Result<T, Errno>;

/// The kernel returns results in `-4095..=-1` on error (ARCHITECTURE.md §5).
pub const SYSCALL_ERR_MAX: isize = 4095;

/// True when a raw syscall result is an error.
#[inline]
pub fn syscall_failed(ret: isize) -> bool {
    (-SYSCALL_ERR_MAX..0).contains(&ret)
}

/// Converts a raw syscall result into a `Result`.
#[inline]
pub fn check(ret: isize) -> Result<usize> {
    if syscall_failed(ret) {
        Err(Errno((-ret) as i32))
    } else {
        Ok(ret as usize)
    }
}

macro_rules! errno_table {
    ($($name:ident = $value:expr, $text:expr;)*) => {
        impl Errno {
            $(pub const $name: Errno = Errno($value);)*

            /// The `strerror` text, or `None` for a value outside the table.
            pub fn description(self) -> Option<&'static str> {
                match self.0 {
                    0 => Some("Success"),
                    $($value => Some($text),)*
                    _ => None,
                }
            }

            /// The symbolic name (`"ENOENT"`), or `None` for a value outside the table.
            pub fn name(self) -> Option<&'static str> {
                match self.0 {
                    $($value => Some(stringify!($name)),)*
                    _ => None,
                }
            }
        }

        $(pub const $name: Errno = Errno::$name;)*
    };
}

errno_table! {
    EPERM = 1, "Operation not permitted";
    ENOENT = 2, "No such file or directory";
    ESRCH = 3, "No such process";
    EINTR = 4, "Interrupted system call";
    EIO = 5, "Input/output error";
    E2BIG = 7, "Argument list too long";
    ENOEXEC = 8, "Exec format error";
    EBADF = 9, "Bad file descriptor";
    ECHILD = 10, "No child processes";
    EAGAIN = 11, "Resource temporarily unavailable";
    ENOMEM = 12, "Cannot allocate memory";
    EACCES = 13, "Permission denied";
    EFAULT = 14, "Bad address";
    EBUSY = 16, "Device or resource busy";
    EEXIST = 17, "File exists";
    ENODEV = 19, "No such device";
    ENOTDIR = 20, "Not a directory";
    EISDIR = 21, "Is a directory";
    EINVAL = 22, "Invalid argument";
    EMFILE = 24, "Too many open files";
    ENOTTY = 25, "Inappropriate ioctl for device";
    ENOSPC = 28, "No space left on device";
    ESPIPE = 29, "Illegal seek";
    EROFS = 30, "Read-only file system";
    EPIPE = 32, "Broken pipe";
    ERANGE = 34, "Numerical result out of range";
    ENAMETOOLONG = 36, "File name too long";
    ENOSYS = 38, "Function not implemented";
    ENOTEMPTY = 39, "Directory not empty";
    ELOOP = 40, "Too many levels of symbolic links";
    EOVERFLOW = 75, "Value too large for defined data type";
    ENOTSOCK = 88, "Socket operation on non-socket";
    EAFNOSUPPORT = 97, "Address family not supported";
    EADDRINUSE = 98, "Address already in use";
    ETIMEDOUT = 110, "Connection timed out";
    ECONNREFUSED = 111, "Connection refused";
    EINPROGRESS = 115, "Operation now in progress";
}

/// `EWOULDBLOCK` is the same value as `EAGAIN` on Linux.
pub const EWOULDBLOCK: Errno = EAGAIN;

impl Errno {
    pub const EWOULDBLOCK: Errno = EAGAIN;

    /// The raw errno value.
    #[inline]
    pub fn raw(self) -> i32 {
        self.0
    }
}

impl fmt::Display for Errno {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.description() {
            Some(text) => f.write_str(text),
            None => write!(f, "{}", self.0),
        }
    }
}

impl fmt::Debug for Errno {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.name() {
            Some(name) => f.write_str(name),
            None => write!(f, "Errno({})", self.0),
        }
    }
}
