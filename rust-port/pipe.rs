use crate::ffi::c_int;
use crate::io::{self, BorrowedCursor};
use crate::fmt;

const O_CLOEXEC: c_int = 0o2000000;

unsafe extern "C" {
    fn read(fd: c_int, buf: *mut crate::ffi::c_void, count: usize) -> isize;
    fn write(fd: c_int, buf: *const crate::ffi::c_void, count: usize) -> isize;
    fn close(fd: c_int) -> c_int;
    fn pipe2(fds: *mut c_int, flags: c_int) -> c_int;
    fn slop_std_dup(fd: c_int) -> c_int;
}

pub struct Pipe {
    fd: c_int,
}

impl Pipe {
    fn from_fd(fd: c_int) -> Self {
        Self { fd }
    }

    pub(crate) fn from_raw(fd: c_int) -> Self {
        Self { fd }
    }

    pub(crate) fn raw_fd(&self) -> c_int { self.fd }

    pub(crate) fn into_raw(self) -> c_int {
        let fd = self.fd;
        core::mem::forget(self);
        fd
    }

    pub fn try_clone(&self) -> io::Result<Self> {
        // SAFETY: F_DUPFD_CLOEXEC duplicates this live descriptor.
        let fd = unsafe { slop_std_dup(self.fd) };
        if fd < 0 { Err(io::Error::last_os_error()) } else { Ok(Self::from_fd(fd)) }
    }

    pub fn read(&self, buf: &mut [u8]) -> io::Result<usize> {
        // SAFETY: buf is writable for its whole length for this call.
        let n = unsafe { read(self.fd, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }

    pub fn read_buf(&self, mut cursor: BorrowedCursor<'_, u8>) -> io::Result<()> {
        let buf = cursor.ensure_init();
        let n = self.read(buf)?;
        cursor.advance_checked(n);
        Ok(())
    }

    pub fn read_vectored(&self, bufs: &mut [io::IoSliceMut<'_>]) -> io::Result<usize> {
        if let Some(buf) = bufs.iter_mut().find(|b| !b.is_empty()) {
            self.read(&mut **buf)
        } else {
            Ok(0)
        }
    }

    pub fn is_read_vectored(&self) -> bool {
        false
    }

    pub fn read_to_end(&self, out: &mut Vec<u8>) -> io::Result<usize> {
        let mut buf = [0u8; 8192];
        let mut total = 0;
        loop {
            let n = match self.read(&mut buf) {
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                result => result?,
            };
            if n == 0 {
                break;
            }
            out.extend_from_slice(&buf[..n]);
            total += n;
        }
        Ok(total)
    }

    pub fn write(&self, buf: &[u8]) -> io::Result<usize> {
        // SAFETY: buf is readable for its whole length for this call.
        let n = unsafe { write(self.fd, buf.as_ptr().cast(), buf.len()) };
        if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
    }

    pub fn write_vectored(&self, bufs: &[io::IoSlice<'_>]) -> io::Result<usize> {
        if let Some(buf) = bufs.iter().find(|b| !b.is_empty()) {
            self.write(buf)
        } else {
            Ok(0)
        }
    }

    pub fn is_write_vectored(&self) -> bool {
        false
    }

    #[allow(dead_code)]
    pub fn diverge(&self) -> ! {
        core::intrinsics::abort()
    }
}

impl Drop for Pipe {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: this Pipe owns the descriptor.
            unsafe { close(self.fd) };
        }
    }
}

impl fmt::Debug for Pipe {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Pipe").field("fd", &self.fd).finish()
    }
}

pub fn pipe() -> io::Result<(Pipe, Pipe)> {
    let mut fds = [-1, -1];
    // SAFETY: fds points to two c_int slots; O_CLOEXEC is applied atomically.
    if unsafe { pipe2(fds.as_mut_ptr(), O_CLOEXEC) } != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok((Pipe::from_fd(fds[0]), Pipe::from_fd(fds[1])))
}
