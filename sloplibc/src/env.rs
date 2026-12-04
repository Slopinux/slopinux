//! Program arguments, the environment and the auxiliary vector (D-016).
//!
//! The environment starts as the kernel's array on the initial stack. The first
//! [`set`] copies the pointer array into the heap (the strings stay where they are)
//! and tracks which strings sloplibc allocated, so a replaced or removed string is
//! freed only if sloplibc made it. [`unset`] never allocates: it removes entries in
//! place. The array is kept in the kernel's own shape (NULL-terminated pointers to
//! `NAME=value` strings) so that [`environ`] can be handed to `execve` directly.

use alloc::vec::Vec;
use core::ptr;

use crate::cstr::bytes_from_ptr;
use crate::errno::{Errno, Result};
use crate::global::Global;
use crate::heap;

struct State {
    argc: usize,
    argv: *const *const u8,
    /// The current environment array, or null.
    environ: *mut *mut u8,
    /// First auxv entry (after the NULL that terminates envp), or null.
    auxv: *const usize,
    /// The array `set` manages, or null.
    own_array: *mut *mut u8,
    /// `own_str[i]` is non-zero when `own_array[i]` was allocated here.
    own_str: *mut u8,
    /// Entries `own_array` can hold, terminator included.
    own_cap: usize,
}

static STATE: Global<State> = Global::new(State {
    argc: 0,
    argv: ptr::null(),
    environ: ptr::null_mut(),
    auxv: ptr::null(),
    own_array: ptr::null_mut(),
    own_str: ptr::null_mut(),
    own_cap: 0,
});

/// Records the initial stack contents. Called once by the startup code.
///
/// # Safety
///
/// `argv` and `envp` must be the kernel's NULL-terminated arrays, with the auxiliary
/// vector following `envp`'s terminator.
pub(crate) unsafe fn init(argc: isize, argv: *const *const u8, envp: *const *const u8) {
    STATE.with(|s| {
        s.argc = if argc > 0 { argc as usize } else { 0 };
        s.argv = argv;
        s.environ = envp as *mut *mut u8;
        if !envp.is_null() {
            let mut end = envp;
            // SAFETY: the kernel terminates envp with a NULL entry and places the
            // auxiliary vector right after it.
            unsafe {
                while !(*end).is_null() {
                    end = end.add(1);
                }
                s.auxv = end.add(1).cast::<usize>();
            }
        }
    });
}

/// Number of program arguments, the program name included.
pub fn argc() -> usize {
    STATE.with(|s| s.argc)
}

/// The `index`-th program argument (`0` is the program name), if there is one.
pub fn arg(index: usize) -> Option<&'static [u8]> {
    STATE.with(|s| {
        if index >= s.argc || s.argv.is_null() {
            return None;
        }
        // SAFETY: the kernel provides argc valid NUL-terminated strings that live on
        // the initial stack for the whole life of the process.
        unsafe {
            let p = *s.argv.add(index);
            if p.is_null() {
                None
            } else {
                Some(bytes_from_ptr(p))
            }
        }
    })
}

/// Iterator over the program arguments, the program name first.
pub struct Args {
    next: usize,
    end: usize,
}

/// The program arguments, the program name first.
pub fn args() -> Args {
    Args { next: 0, end: argc() }
}

impl Iterator for Args {
    type Item = &'static [u8];

    fn next(&mut self) -> Option<&'static [u8]> {
        if self.next >= self.end {
            return None;
        }
        let item = arg(self.next);
        self.next += 1;
        item
    }

    fn size_hint(&self) -> (usize, Option<usize>) {
        let left = self.end - self.next;
        (left, Some(left))
    }
}

impl ExactSizeIterator for Args {}

/// A valid name is non-empty and contains neither `=` nor NUL.
fn valid_name(name: &[u8]) -> bool {
    !name.is_empty() && !name.iter().any(|&b| b == b'=' || b == 0)
}

/// Does the entry at `entry` (`NAME=value`) define `name`?
///
/// # Safety
///
/// `entry` must point to a NUL-terminated string.
unsafe fn entry_matches(entry: *const u8, name: &[u8]) -> bool {
    // SAFETY: the comparison stops at the entry's terminator: a NUL never equals a
    // name byte (names contain no NUL), so no byte past it is read.
    unsafe {
        for (i, &byte) in name.iter().enumerate() {
            if *entry.add(i) != byte {
                return false;
            }
        }
        *entry.add(name.len()) == b'='
    }
}

/// # Safety
///
/// `env` must be null or a NULL-terminated pointer array.
unsafe fn env_count(env: *mut *mut u8) -> usize {
    let mut n = 0;
    // SAFETY: the array is NULL-terminated.
    unsafe {
        while !env.is_null() && !(*env.add(n)).is_null() {
            n += 1;
        }
    }
    n
}

/// Pointer to the value of `name` in the current environment, or null.
unsafe fn find_value(s: &State, name: &[u8]) -> *const u8 {
    let mut env = s.environ;
    // SAFETY: environ is null or a NULL-terminated array of NUL-terminated strings.
    unsafe {
        while !env.is_null() && !(*env).is_null() {
            if entry_matches(*env, name) {
                return (*env).add(name.len() + 1);
            }
            env = env.add(1);
        }
    }
    ptr::null()
}

/// The value of the environment variable `name`, copied out. `None` if it is unset
/// or `name` is not a valid name.
pub fn get(name: &[u8]) -> Option<Vec<u8>> {
    if !valid_name(name) {
        return None;
    }
    STATE.with(|s| {
        // SAFETY: find_value returns null or a pointer into a live entry.
        unsafe {
            let value = find_value(s, name);
            if value.is_null() {
                None
            } else {
                Some(bytes_from_ptr(value).to_vec())
            }
        }
    })
}

/// True when `name` is set (to any value, including the empty one).
pub fn is_set(name: &[u8]) -> bool {
    // SAFETY: find_value only reads live entries.
    valid_name(name) && STATE.with(|s| unsafe { !find_value(s, name).is_null() })
}

/// Makes `environ` an array `set` owns, with room for one more entry.
unsafe fn own_environ(s: &mut State) -> Result<()> {
    // SAFETY: environ is null or NULL-terminated; the copies below stay inside the
    // freshly allocated arrays (cap >= count + 2).
    unsafe {
        let count = env_count(s.environ);
        let managed = s.environ == s.own_array && !s.own_array.is_null();
        if managed && count + 2 <= s.own_cap {
            return Ok(());
        }
        if count > (usize::MAX / core::mem::size_of::<*mut u8>()) / 4 {
            return Err(Errno::ENOMEM);
        }
        let cap = (count + 2) * 2;
        let array = heap::malloc(cap * core::mem::size_of::<*mut u8>()).cast::<*mut u8>();
        if array.is_null() {
            return Err(Errno::ENOMEM);
        }
        let flags = heap::malloc(cap);
        if flags.is_null() {
            heap::free(array.cast());
            return Err(Errno::ENOMEM);
        }
        for i in 0..count {
            *array.add(i) = *s.environ.add(i);
            *flags.add(i) = if managed { *s.own_str.add(i) } else { 0 };
        }
        *array.add(count) = ptr::null_mut();

        if managed {
            heap::free(s.own_array.cast());
        }
        heap::free(s.own_str);
        s.own_array = array;
        s.own_str = flags;
        s.own_cap = cap;
        s.environ = array;
        Ok(())
    }
}

/// Sets the environment variable `name` to `value`. With `overwrite` false an
/// existing value is kept. Fails with `EINVAL` for an invalid name (empty, or
/// containing `=` or NUL) or a value containing NUL, and with `ENOMEM`.
pub fn set(name: &[u8], value: &[u8], overwrite: bool) -> Result<()> {
    if !valid_name(name) || value.contains(&0) {
        return Err(Errno::EINVAL);
    }
    STATE.with(|s| {
        // SAFETY: all pointers come from the environment array or from malloc, and
        // every write stays inside the allocation it was sized for.
        unsafe {
            if !overwrite && !find_value(s, name).is_null() {
                return Ok(());
            }
            let total = name
                .len()
                .checked_add(value.len())
                .and_then(|v| v.checked_add(2))
                .ok_or(Errno::ENOMEM)?;
            let entry = heap::malloc(total);
            if entry.is_null() {
                return Err(Errno::ENOMEM);
            }
            ptr::copy_nonoverlapping(name.as_ptr(), entry, name.len());
            *entry.add(name.len()) = b'=';
            ptr::copy_nonoverlapping(value.as_ptr(), entry.add(name.len() + 1), value.len());
            *entry.add(total - 1) = 0;

            if let Err(error) = own_environ(s) {
                heap::free(entry);
                return Err(error);
            }

            let count = env_count(s.own_array);
            for i in 0..count {
                if entry_matches(*s.own_array.add(i), name) {
                    if *s.own_str.add(i) != 0 {
                        heap::free(*s.own_array.add(i));
                    }
                    *s.own_array.add(i) = entry;
                    *s.own_str.add(i) = 1;
                    return Ok(());
                }
            }
            *s.own_array.add(count) = entry;
            *s.own_str.add(count) = 1;
            *s.own_array.add(count + 1) = ptr::null_mut();
            Ok(())
        }
    })
}

/// Removes every definition of `name` (the initial environment may repeat one).
/// Fails with `EINVAL` for an invalid name.
pub fn unset(name: &[u8]) -> Result<()> {
    if !valid_name(name) {
        return Err(Errno::EINVAL);
    }
    STATE.with(|s| {
        if s.environ.is_null() {
            return Ok(());
        }
        let managed = s.environ == s.own_array;
        // SAFETY: the array is NULL-terminated and writable (the initial stack or our
        // own allocation); entries only move towards the front.
        unsafe {
            let mut to = 0;
            let mut from = 0;
            while !(*s.environ.add(from)).is_null() {
                let entry = *s.environ.add(from);
                if entry_matches(entry, name) {
                    if managed && *s.own_str.add(from) != 0 {
                        heap::free(entry);
                    }
                } else {
                    *s.environ.add(to) = entry;
                    if managed {
                        *s.own_str.add(to) = *s.own_str.add(from);
                    }
                    to += 1;
                }
                from += 1;
            }
            *s.environ.add(to) = ptr::null_mut();
        }
        Ok(())
    })
}

/// Calls `f` with every `NAME=value` entry, in order. `f` must not change the
/// environment (doing so panics).
pub fn for_each(mut f: impl FnMut(&[u8])) {
    STATE.with(|s| {
        let mut env = s.environ;
        // SAFETY: environ is null or a NULL-terminated array of NUL-terminated
        // strings, and it cannot change while STATE is borrowed.
        unsafe {
            while !env.is_null() && !(*env).is_null() {
                f(bytes_from_ptr(*env));
                env = env.add(1);
            }
        }
    });
}

/// A copy of every `NAME=value` entry, in order.
pub fn vars() -> Vec<Vec<u8>> {
    let mut all = Vec::new();
    for_each(|entry| all.push(entry.to_vec()));
    all
}

/// The current environment in the shape `execve` wants: a NULL-terminated array of
/// NUL-terminated strings, or null if there is none. The pointer is invalidated by
/// the next [`set`] or [`unset`].
pub fn environ() -> *const *const u8 {
    STATE.with(|s| s.environ as *const *const u8)
}

/// The value of the auxiliary vector entry `key` (an `AT_*` constant), if present.
pub fn auxv(key: usize) -> Option<usize> {
    STATE.with(|s| {
        let mut entry = s.auxv;
        if entry.is_null() {
            return None;
        }
        // SAFETY: the kernel terminates the auxiliary vector with an AT_NULL pair.
        unsafe {
            while *entry != AT_NULL {
                if *entry == key {
                    return Some(*entry.add(1));
                }
                entry = entry.add(2);
            }
        }
        None
    })
}

/// Address of the first auxiliary vector entry, or null. Exposed for the startup
/// tests, which check its placement after `envp`.
pub fn auxv_ptr() -> *const usize {
    STATE.with(|s| s.auxv)
}

/// Auxiliary vector keys (getauxval(3), the x86_64 SysV ABI).
pub const AT_NULL: usize = 0;
pub const AT_PAGESZ: usize = 6;
pub const AT_UID: usize = 11;
pub const AT_RANDOM: usize = 25;
