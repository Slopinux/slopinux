unsafe extern "C" {
    fn getrandom(buf: *mut u8, size: usize, flags: u32) -> isize;
}

pub fn fill_bytes(mut dest: &mut [u8]) {
    while !dest.is_empty() {
        // SAFETY: the kernel fills at most the remaining slice.
        let n = unsafe { getrandom(dest.as_mut_ptr(), dest.len(), 0) };
        if n < 0 && crate::io::Error::last_os_error().kind() == crate::io::ErrorKind::Interrupted {
            continue;
        }
        if n <= 0 {
            rtabort!("sloplibc: no random data");
        }
        dest = &mut dest[n as usize..];
    }
}
