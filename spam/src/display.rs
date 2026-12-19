//! Terminal-safe output (review of PR #124, item 7; D-114 "Terminal-safe
//! output"). Repository metadata, package metadata and arguments may carry
//! characters that change how a terminal shows text: control characters
//! (Unicode Cc: C0, DEL and C1), format characters (Cf: bidirectional
//! overrides and isolates, zero-width characters, the byte-order mark, …) and
//! the line and paragraph separators (Zl, Zp). The rule, applied to every
//! human-readable line SPAM prints: each such character is written as
//! `\u{X}` (lowercase hex, Rust's notation); everything else, including other
//! non-ASCII text and backslashes, is written unchanged. `--json` output
//! writes the same characters as JSON `\uXXXX` escapes (`json::to_string_terminal`),
//! so it stays valid JSON that decodes to the original text. Text is always
//! valid UTF-8 here (arguments, metadata and paths are checked UTF-8), so
//! there are no invalid bytes to show.
//!
//! A name, path or message embedded in human output is passed through [`line`]
//! before it is joined into its line: a line break inside it becomes `\u{a}`,
//! so it cannot start a forged line. [`lines`] is only for human text SPAM
//! itself splits into lines (its own line breaks stay); standard-error messages
//! are one [`line`]. `--json` values keep their original text.
use alloc::{format, string::String};

/// The Unicode format characters (general category Cf, Unicode 15.1) and the
/// line and paragraph separators (Zl U+2028, Zp U+2029, inside 2028..=202E).
fn format_or_separator(c: char) -> bool {
    matches!(
        c as u32,
        0x00AD
            | 0x0600..=0x0605
            | 0x061C
            | 0x06DD
            | 0x070F
            | 0x0890..=0x0891
            | 0x08E2
            | 0x180E
            | 0x200B..=0x200F
            | 0x2028..=0x202E
            | 0x2060..=0x2064
            | 0x2066..=0x206F
            | 0xFEFF
            | 0xFFF9..=0xFFFB
            | 0x110BD
            | 0x110CD
            | 0x13430..=0x1343F
            | 0x1BCA0..=0x1BCA3
            | 0x1D173..=0x1D17A
            | 0xE0001
            | 0xE0020..=0xE007F
    )
}

/// Whether `c` must not reach a terminal raw.
pub fn unsafe_char(c: char) -> bool {
    c.is_control() || format_or_separator(c)
}

/// One line of human output with every unsafe character escaped (a line break
/// inside `text` is escaped too).
pub fn line(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for c in text.chars() {
        if unsafe_char(c) {
            out.push_str(&format!("\\u{{{:x}}}", c as u32));
        } else {
            out.push(c);
        }
    }
    out
}

/// Several lines of human output SPAM itself splits: each line escaped, the `\n`
/// between them kept. Embedded names/paths/messages must already have gone
/// through [`line`] (or each line through it), so they add no line break here.
pub fn lines(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for (i, l) in text.split('\n').enumerate() {
        if i > 0 {
            out.push('\n');
        }
        out.push_str(&line(l));
    }
    out
}
