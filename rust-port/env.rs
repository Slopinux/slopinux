//! Environment access for the native Slopinux target.
#![forbid(unsafe_op_in_unsafe_fn)]

use crate::ffi::{CStr, CString, OsStr, OsString, c_char, c_int};
use crate::io;
use crate::sync::{PoisonError, RwLock, RwLockReadGuard, RwLockWriteGuard};
use core::ptr;

pub use super::common::Env;

static ENV_LOCK: RwLock<()> = RwLock::new(());

unsafe extern "C" {
    #[link_name = "getenv"]
    fn c_getenv(name: *const c_char) -> *const c_char;
    #[link_name = "setenv"]
    fn c_setenv(name: *const c_char, value: *const c_char, overwrite: c_int) -> c_int;
    #[link_name = "unsetenv"]
    fn c_unsetenv(name: *const c_char) -> c_int;
    fn slop_std_env_copy(index: c_int, buf: *mut c_char, cap: usize) -> c_int;
}

fn read_lock() -> RwLockReadGuard<'static, ()> {
    ENV_LOCK.read().unwrap_or_else(PoisonError::into_inner)
}

fn write_lock() -> RwLockWriteGuard<'static, ()> {
    ENV_LOCK.write().unwrap_or_else(PoisonError::into_inner)
}

#[allow(dead_code)]
pub fn env_read_lock() -> impl Drop {
    read_lock()
}

fn os_from_bytes(bytes: &[u8]) -> OsString {
    // SAFETY: Slopinux selects the byte-string OsStr representation; all
    // bytes copied from the C environment are valid in that representation.
    unsafe { OsString::from_encoded_bytes_unchecked(bytes.to_vec()) }
}

fn parse_entry(entry: &[u8]) -> Option<(OsString, OsString)> {
    if entry.is_empty() {
        return None;
    }
    let split = entry[1..].iter().position(|&b| b == b'=')? + 1;
    Some((os_from_bytes(&entry[..split]), os_from_bytes(&entry[split + 1..])))
}

pub fn env() -> Env {
    let _guard = read_lock();
    let mut result = Vec::new();
    let mut index = 0;
    loop {
        // SAFETY: passing a NULL buffer and zero capacity queries the length.
        let len = unsafe { slop_std_env_copy(index, ptr::null_mut(), 0) };
        if len < 0 {
            break;
        }
        let mut buf = vec![0u8; len as usize + 1];
        // SAFETY: buf has room for the value and its trailing NUL.
        let copied = unsafe { slop_std_env_copy(index, buf.as_mut_ptr().cast::<c_char>(), buf.len()) };
        if copied < 0 || copied as usize != len as usize {
            break;
        }
        buf.truncate(len as usize);
        if let Some(pair) = parse_entry(&buf) {
            result.push(pair);
        }
        index += 1;
    }
    Env::new(result)
}

pub fn getenv(key: &OsStr) -> Option<OsString> {
    let bytes = key.as_encoded_bytes();
    let c_key = CString::new(bytes).ok()?;
    let _guard = read_lock();
    // SAFETY: c_key is NUL-terminated; the returned pointer is copied before
    // another environment lookup or mutation can replace it.
    let value = unsafe { c_getenv(c_key.as_ptr()) };
    if value.is_null() {
        return None;
    }
    // SAFETY: the C runtime promises a terminated string at this pointer.
    let bytes = unsafe { CStr::from_ptr(value) }.to_bytes();
    Some(os_from_bytes(bytes))
}

pub unsafe fn setenv(key: &OsStr, value: &OsStr) -> io::Result<()> {
    let c_key = CString::new(key.as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "environment key contains NUL"))?;
    let c_value = CString::new(value.as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "environment value contains NUL"))?;
    let _guard = write_lock();
    // SAFETY: both C strings are live and NUL-terminated for this call.
    let rc = unsafe { c_setenv(c_key.as_ptr(), c_value.as_ptr(), 1) };
    if rc == 0 { Ok(()) } else { Err(io::Error::last_os_error()) }
}

pub unsafe fn unsetenv(key: &OsStr) -> io::Result<()> {
    let c_key = CString::new(key.as_encoded_bytes())
        .map_err(|_| io::const_error!(io::ErrorKind::InvalidInput, "environment key contains NUL"))?;
    let _guard = write_lock();
    // SAFETY: c_key is live and NUL-terminated for this call.
    let rc = unsafe { c_unsetenv(c_key.as_ptr()) };
    if rc == 0 { Ok(()) } else { Err(io::Error::last_os_error()) }
}
