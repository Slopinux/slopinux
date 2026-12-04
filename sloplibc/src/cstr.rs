//! NUL-terminated strings for the kernel boundary.
//!
//! Slopinux code passes paths and names as byte slices. The kernel wants a pointer to
//! a NUL-terminated string, so the wrappers copy each slice into a buffer on the stack
//! ([`with_path`]) or, for `execve` argument vectors, into owned storage
//! ([`CStringArray`]).

use alloc::vec::Vec;
use core::mem::MaybeUninit;

use crate::errno::{Errno, Result};

/// Longest path the kernel accepts, including the terminating NUL (PATH_MAX).
pub const PATH_MAX: usize = 4096;

/// Calls `f` with a NUL-terminated copy of `path`.
///
/// Fails with `EINVAL` if `path` contains a NUL byte (the kernel would silently see a
/// shorter path) and with `ENAMETOOLONG` if it does not fit in `PATH_MAX` bytes with
/// its terminator, which is the error the kernel itself reports for such a path.
pub fn with_path<R>(path: &[u8], f: impl FnOnce(*const u8) -> Result<R>) -> Result<R> {
    if path.len() >= PATH_MAX {
        return Err(Errno::ENAMETOOLONG);
    }
    if path.contains(&0) {
        return Err(Errno::EINVAL);
    }
    let mut buf = MaybeUninit::<[u8; PATH_MAX]>::uninit();
    let ptr = buf.as_mut_ptr().cast::<u8>();
    // SAFETY: path.len() < PATH_MAX, so the copy and the terminator fit in `buf`,
    // and the two regions cannot overlap (buf is a fresh local).
    unsafe {
        core::ptr::copy_nonoverlapping(path.as_ptr(), ptr, path.len());
        ptr.add(path.len()).write(0);
    }
    f(ptr)
}

/// The bytes of the NUL-terminated string at `ptr`, without the terminator.
///
/// # Safety
///
/// `ptr` must point to a NUL-terminated string that stays valid and unmodified for
/// the lifetime `'a` the caller chooses.
pub unsafe fn bytes_from_ptr<'a>(ptr: *const u8) -> &'a [u8] {
    // SAFETY: the caller guarantees a terminated string valid for 'a.
    unsafe { core::slice::from_raw_parts(ptr, crate::mem::strlen(ptr.cast())) }
}

/// The part of `buf` before its first NUL byte (all of it if there is none). Kernel
/// structures such as `utsname` hold fixed-size NUL-terminated fields.
pub fn until_nul(buf: &[u8]) -> &[u8] {
    match buf.iter().position(|&b| b == 0) {
        Some(end) => &buf[..end],
        None => buf,
    }
}

/// An owned, NULL-terminated array of NUL-terminated strings: the shape `execve`
/// wants for `argv` and `envp`. Build it before `fork` so that the child does not
/// need to allocate.
pub struct CStringArray {
    strings: Vec<Vec<u8>>,
    pointers: Vec<*const u8>,
}

impl CStringArray {
    pub fn new() -> Self {
        let mut pointers = Vec::new();
        pointers.push(core::ptr::null());
        CStringArray { strings: Vec::new(), pointers }
    }

    /// Builds an array from `items`. Fails with `EINVAL` if one contains a NUL byte.
    pub fn from_slices(items: &[&[u8]]) -> Result<Self> {
        let mut array = CStringArray::new();
        for item in items {
            array.push(item)?;
        }
        Ok(array)
    }

    /// Appends a copy of `item`. Fails with `EINVAL` if it contains a NUL byte.
    pub fn push(&mut self, item: &[u8]) -> Result<()> {
        if item.contains(&0) {
            return Err(Errno::EINVAL);
        }
        let mut owned = Vec::with_capacity(item.len() + 1);
        owned.extend_from_slice(item);
        owned.push(0);
        // The heap buffer of `owned` does not move when the Vec itself is moved into
        // `strings`, so the pointer stays valid for as long as `self` lives.
        let ptr = owned.as_ptr();
        self.strings.push(owned);
        let last = self.pointers.len() - 1;
        self.pointers[last] = ptr;
        self.pointers.push(core::ptr::null());
        Ok(())
    }

    pub fn len(&self) -> usize {
        self.strings.len()
    }

    pub fn is_empty(&self) -> bool {
        self.strings.is_empty()
    }

    /// The `i`-th string without its terminator.
    pub fn get(&self, i: usize) -> Option<&[u8]> {
        self.strings.get(i).map(|s| &s[..s.len() - 1])
    }

    /// Pointer to the NULL-terminated pointer array, valid while `self` is alive and
    /// not modified.
    pub fn as_ptr(&self) -> *const *const u8 {
        self.pointers.as_ptr()
    }
}

impl Default for CStringArray {
    fn default() -> Self {
        Self::new()
    }
}
