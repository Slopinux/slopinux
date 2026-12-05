//! The program's arguments as byte strings (not `str`: arguments need not be UTF-8).

use crate::ffi;

/// An iterator over the arguments, `argv[0]` first.
pub struct Args {
    argv: *const *const u8,
    next: usize,
    count: usize,
}

impl Args {
    /// # Safety
    ///
    /// `argv` points to `argc` pointers to NUL-terminated strings that stay valid for
    /// the whole process (the kernel's initial stack), or `argc` is at most 0.
    pub unsafe fn from_raw(argc: ffi::c_int, argv: *const *const u8) -> Args {
        let count = if argv.is_null() { 0 } else { usize::try_from(argc).unwrap_or(0) };
        Args { argv, next: 0, count }
    }
}

impl Iterator for Args {
    type Item = &'static [u8];

    fn next(&mut self) -> Option<&'static [u8]> {
        if self.next >= self.count {
            return None;
        }
        // SAFETY: `next < count`, and `from_raw`'s caller guarantees `count` valid,
        // NUL-terminated strings that live as long as the process.
        let arg = unsafe {
            let s = *self.argv.add(self.next);
            if s.is_null() {
                return None;
            }
            core::slice::from_raw_parts(s, ffi::strlen(s.cast()))
        };
        self.next += 1;
        Some(arg)
    }

    fn size_hint(&self) -> (usize, Option<usize>) {
        let left = self.count - self.next;
        (0, Some(left))
    }
}
