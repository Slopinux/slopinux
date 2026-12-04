//! `set -x` trace lines (D-036). A line is collected in memory and written with a
//! single write(2), so lines from pipeline stages tracing at the same time do not
//! interleave (PR #33 review).

use alloc::vec::Vec;

use sloplibc::fd;

use crate::shell::{one_of, Shell};
use crate::variables;

pub struct Trace {
    text: Vec<u8>,
}

impl Trace {
    /// Starts a line with `$PS4`, or `+ ` if it is unset.
    pub fn start(shell: &Shell) -> Trace {
        let text = variables::get(shell, b"PS4").unwrap_or_else(|| b"+ ".to_vec());
        Trace { text }
    }

    pub fn text(&mut self, text: &[u8]) {
        self.text.extend_from_slice(text);
    }

    /// A word, quoted when the shell would read it differently, after `before` (if
    /// not NUL).
    pub fn word(&mut self, word: &[u8], before: u8) {
        let plain = !word.is_empty()
            && word.iter().all(|&c| one_of(c, b"_-./:=,+@%^") || c.is_ascii_alphanumeric());
        if before != 0 {
            self.text.push(before);
        }
        if plain {
            self.text.extend_from_slice(word);
            return;
        }
        self.text.push(b'\'');
        for &c in word {
            if c == b'\'' {
                self.text.extend_from_slice(b"'\\''");
            } else {
                self.text.push(c);
            }
        }
        self.text.push(b'\'');
    }

    /// Ends the line and writes it. Tracing is a diagnostic: a failed write does
    /// not make the command fail.
    pub fn finish(mut self) {
        self.text.push(b'\n');
        let _ = fd::write_all(fd::STDERR, &self.text);
    }
}
