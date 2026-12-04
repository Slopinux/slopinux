//! Presentation-only lexical colouring of the editor's draft (D-042). It neither
//! runs expansions nor decides whether the input is valid.

use crate::shell::one_of;
use crate::word::word_end;

/// How one byte of the editing row is drawn.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Style {
    Plain,
    Quote,
    Operator,
    Dim,
}

/// Styles `text[start..end]` into `styles` (one entry per byte). The scan starts at
/// the start of the command so the visible row inherits a quote opened on an
/// earlier physical line.
pub fn highlight(text: &[u8], start: usize, end: usize, styles: &mut [Style]) {
    let mut quote = 0u8;
    let mut comment = false;
    let mut escaped = false;
    let mut word_start = true;
    for (i, &c) in text.iter().enumerate().take(end) {
        let mut style = Style::Plain;
        if comment {
            if c == b'\n' {
                comment = false;
                word_start = true;
            } else {
                style = Style::Dim;
            }
        } else if escaped {
            escaped = false;
            if quote != 0 {
                style = Style::Quote;
            }
            if c != b'\n' {
                word_start = false;
            }
        } else if quote != 0 {
            style = Style::Quote;
            if c == quote {
                quote = 0;
            } else if quote == b'"' && c == b'\\' {
                escaped = true;
            }
        } else if c == b'\\' {
            escaped = true;
        } else if c == b'\'' || c == b'"' {
            quote = c;
            word_start = false;
            style = Style::Quote;
        } else if c == b'#' && word_start {
            comment = true;
            style = Style::Dim;
        } else {
            word_start = word_end(c);
            if one_of(c, b";|&<>()") {
                style = Style::Operator;
            }
        }
        if i >= start {
            if let Some(slot) = styles.get_mut(i - start) {
                *slot = style;
            }
        }
    }
}
