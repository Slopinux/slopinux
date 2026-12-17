//! Process paths for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

use crate::ffi::{CString, OsStr, OsString, c_char, c_int};
use crate::io;
use crate::path::{Path, PathBuf};
use crate::sys::env::getenv;
use core::marker::PhantomData;

pub fn getcwd() -> io::Result<PathBuf> {
    let mut size = 4096usize;
    loop {
        let mut buf = vec![0u8; size];
        // SAFETY: the libc writes at most size bytes and returns genptr on success.
        let ptr = unsafe { slop_getcwd(buf.as_mut_ptr().cast::<c_char>(), size) };
        if !ptr.is_null() {
            let len = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
            buf.truncate(len);
            return Ok(PathBuf::from(os_from_bytes(&buf)));
        }
        let err = io::Error::last_os_error();
        if err.raw_os_error() == Some(34) && size < 65536 {
            size *= 2;
            continue;
        }
        return Err(err);
    }
}

unsafe extern "C" {
    #[link_name = "getcwd"]
    fn slop_getcwd(buf: *mut c_char, size: usize) -> *mut c_char;
    #[link_name = "chdir"]
    fn slop_chdir(path: *const c_char) -> c_int;
    #[link_name = "readlink"]
    fn slop_readlink(path: *const c_char, buf: *mut c_char, size: usize) -> isize;
}

fn path_cstring(path: &Path) -> io::Result<CString> {
    CString::new(path.as_os_str().as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "path contains NUL"))
}

fn os_from_bytes(bytes: &[u8]) -> OsString {
    // SAFETY: Slopinux uses the byte-string OsStr representation.
    unsafe { OsString::from_encoded_bytes_unchecked(bytes.to_vec()) }
}

pub fn chdir(path: &Path) -> io::Result<()> {
    let c = path_cstring(path)?;
    // SAFETY: c is NUL-terminated and valid for this call.
    if unsafe { slop_chdir(c.as_ptr()) } == 0 {
        Ok(())
    } else {
        Err(io::Error::last_os_error())
    }
}

pub struct SplitPaths<'a> {
    parts: Vec<PathBuf>,
    index: usize,
    marker: PhantomData<&'a ()>,
}

pub fn split_paths(unparsed: &OsStr) -> SplitPaths<'_> {
    let bytes = unparsed.as_encoded_bytes();
    let parts = bytes
        .split(|&b| b == b':')
        .map(|part| PathBuf::from(os_from_bytes(part)))
        .collect::<Vec<_>>();
    SplitPaths { parts, index: 0, marker: PhantomData }
}

impl<'a> Iterator for SplitPaths<'a> {
    type Item = PathBuf;
    fn next(&mut self) -> Option<PathBuf> {
        let item = self.parts.get(self.index).cloned();
        if item.is_some() {
            self.index += 1;
        }
        item
    }
}

#[derive(Debug)]
pub struct JoinPathsError;

pub fn join_paths<I, T>(paths: I) -> Result<OsString, JoinPathsError>
where
    I: Iterator<Item = T>,
    T: AsRef<OsStr>,
{
    let mut bytes = Vec::new();
    let mut first = true;
    for path in paths {
        let part = path.as_ref().as_encoded_bytes();
        if part.contains(&b':') {
            return Err(JoinPathsError);
        }
        if !first {
            bytes.push(b':');
        }
        first = false;
        bytes.extend_from_slice(part);
    }
    Ok(os_from_bytes(&bytes))
}

impl core::fmt::Display for JoinPathsError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str("path contains a colon")
    }
}

impl crate::error::Error for JoinPathsError {}

pub fn current_exe() -> io::Result<PathBuf> {
    let mut size = 4096usize;
    loop {
        let mut buf = vec![0u8; size];
        let path = b"/proc/self/exe\0";
        // SAFETY: path is NUL-terminated; buf is writable for size bytes.
        let n = unsafe {
            slop_readlink(
                path.as_ptr().cast::<c_char>(),
                buf.as_mut_ptr().cast::<c_char>(),
                size,
            )
        };
        if n < 0 {
            return Err(io::Error::last_os_error());
        }
        if (n as usize) < size {
            buf.truncate(n as usize);
            return Ok(PathBuf::from(os_from_bytes(&buf)));
        }
        if size >= 65536 {
            return Err(io::const_error!(io::ErrorKind::InvalidData, "executable path too long"));
        }
        size *= 2;
    }
}

pub fn temp_dir() -> PathBuf {
    if let Some(dir) = getenv(OsStr::new("TMPDIR")) {
        if !dir.as_encoded_bytes().is_empty() {
            return PathBuf::from(dir);
        }
    }
    PathBuf::from("/tmp")
}

pub fn home_dir() -> Option<PathBuf> {
    getenv(OsStr::new("HOME"))
        .filter(|value| !value.as_encoded_bytes().is_empty())
        .map(PathBuf::from)
}
