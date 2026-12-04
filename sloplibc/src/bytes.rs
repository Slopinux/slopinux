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

/// The index of the first occurrence of `needle` in `haystack`. An empty needle
/// matches at the start.
///
/// This is the plain O(n·m) search (D-014): enough until a component shows a hot
/// path. To find a single byte use `haystack.iter().position(..)`.
pub fn find(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() {
        return Some(0);
    }
    haystack.windows(needle.len()).position(|window| window == needle)
}

/// Splits the next token off the front of `rest`: skips bytes that are in `delims`,
/// then takes bytes up to the next one that is. Returns `None`, leaving `rest`
/// empty, when only delimiters are left.
///
/// Afterwards `rest` starts just behind the single delimiter that ended the token
/// (it is empty if the token ran to the end), so the caller can go on with a
/// different delimiter set or take the remainder as it is. [`tokens`] is the
/// iterator for the common case of one set.
pub fn next_token<'a>(rest: &mut &'a [u8], delims: &[u8]) -> Option<&'a [u8]> {
    let input = *rest;
    let Some(start) = input.iter().position(|b| !delims.contains(b)) else {
        *rest = &[];
        return None;
    };
    let from_token = &input[start..];
    match from_token.iter().position(|b| delims.contains(b)) {
        Some(end) => {
            *rest = &from_token[end + 1..];
            Some(&from_token[..end])
        }
        None => {
            *rest = &[];
            Some(from_token)
        }
    }
}

/// The iterator returned by [`tokens`].
#[derive(Clone)]
pub struct Tokens<'a, 'd> {
    rest: &'a [u8],
    delims: &'d [u8],
}

impl<'a> Tokens<'a, '_> {
    /// What has not been scanned yet: the input behind the delimiter that ended the
    /// last token.
    pub fn rest(&self) -> &'a [u8] {
        self.rest
    }
}

impl<'a> Iterator for Tokens<'a, '_> {
    type Item = &'a [u8];

    fn next(&mut self) -> Option<&'a [u8]> {
        next_token(&mut self.rest, self.delims)
    }
}

/// The non-empty fields of `s` that are separated by runs of bytes from `delims`:
/// `tokens(b"a,b,,c", b",")` yields `a`, `b` and `c`. Leading and trailing
/// delimiters are ignored, and an empty `delims` makes all of a non-empty `s` one
/// token.
pub fn tokens<'a, 'd>(s: &'a [u8], delims: &'d [u8]) -> Tokens<'a, 'd> {
    Tokens { rest: s, delims }
}
