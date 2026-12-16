use crate::io::{self, Read, Write};

unsafe extern "C" {
    fn read(fd: i32, buf: *mut crate::ffi::c_void, size: usize) -> isize;
    fn write(fd: i32, buf: *const crate::ffi::c_void, size: usize) -> isize;
}

pub const STDIN_BUF_SIZE: usize = 8192;
pub struct Stdin;
pub struct Output<const FD: i32>;
pub type Stdout = Output<1>;
pub type Stderr = Output<2>;

fn count(n: isize) -> io::Result<usize> {
    if n < 0 { Err(io::Error::last_os_error()) } else { Ok(n as usize) }
}

impl Stdin {
    pub const fn new() -> Self { Self }
}

impl Read for Stdin {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        // SAFETY: the slice is exclusively borrowed for the synchronous read.
        count(unsafe { read(0, buf.as_mut_ptr().cast(), buf.len()) })
    }
}

impl<const FD: i32> Output<FD> {
    pub const fn new() -> Self { Self }
}

impl<const FD: i32> Write for Output<FD> {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        // SAFETY: write only borrows these bytes until it returns.
        count(unsafe { write(FD, buf.as_ptr().cast(), buf.len()) })
    }

    fn flush(&mut self) -> io::Result<()> {
        // The descriptor layer keeps no userspace buffer.
        Ok(())
    }
}

pub fn is_ebadf(err: &io::Error) -> bool { err.raw_os_error() == Some(9) }
pub fn panic_output() -> Option<Stderr> { Some(Stderr::new()) }
