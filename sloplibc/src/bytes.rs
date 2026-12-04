//! Helpers for byte strings.
//!
//! Slopinux keeps paths, arguments and file contents as `[u8]` (see the crate
//! documentation). This module holds what the slice methods of `core` do not offer.

use core::fmt;

/// Displays a byte string in a formatted message: valid UTF-8 is shown as it is and
/// every invalid sequence as U+FFFD. Meant for diagnostics; to output bytes exactly,
/// write them with [`crate::io::Stream::write_all`] or [`crate::fd::write_all`].
#[derive(Copy, Clone)]
pub struct Lossy<'a>(pub &'a [u8]);

impl fmt::Display for Lossy<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        for chunk in self.0.utf8_chunks() {
            f.write_str(chunk.valid())?;
            if !chunk.invalid().is_empty() {
                f.write_str("\u{fffd}")?;
            }
        }
        Ok(())
    }
}
