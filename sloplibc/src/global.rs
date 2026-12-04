//! Process-wide mutable state.
//!
//! A Slopinux process has one thread and no asynchronous signal handlers (signals are
//! blocked and read through `signalfd`; `sigaction` can only install `SIG_DFL` and
//! `SIG_IGN`, D-019/D-030). Nothing can therefore interrupt a function and re-enter
//! it, which is what makes a `static` holding a `RefCell` sound here. `fork` copies
//! the state into the child, which is again single-threaded.
//!
//! The `RefCell` still matters: it turns an accidental nested borrow (a function that
//! touches a global while its caller holds it) into a panic instead of undefined
//! behaviour.

use core::cell::{RefCell, RefMut};

/// A `static`-friendly cell for single-threaded process state.
pub struct Global<T>(RefCell<T>);

// SAFETY: Slopinux processes are single-threaded and have no asynchronous signal
// handlers (see the module documentation), so the value is never accessed
// concurrently.
unsafe impl<T> Sync for Global<T> {}

impl<T> Global<T> {
    pub const fn new(value: T) -> Self {
        Global(RefCell::new(value))
    }

    /// Borrows the value mutably. Panics if it is already borrowed.
    #[track_caller]
    pub fn borrow_mut(&self) -> RefMut<'_, T> {
        self.0.borrow_mut()
    }

    /// Runs `f` with the value borrowed mutably. Panics if it is already borrowed.
    #[track_caller]
    pub fn with<R>(&self, f: impl FnOnce(&mut T) -> R) -> R {
        f(&mut self.0.borrow_mut())
    }

    /// Like [`Global::with`], but returns `None` instead of panicking when the value
    /// is already borrowed. Used on paths that must not panic, such as the flush at
    /// process exit.
    pub fn try_with<R>(&self, f: impl FnOnce(&mut T) -> R) -> Option<R> {
        match self.0.try_borrow_mut() {
            Ok(mut value) => Some(f(&mut value)),
            Err(_) => None,
        }
    }
}
