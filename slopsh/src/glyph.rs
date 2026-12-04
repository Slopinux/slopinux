//! What the editor treats as one character: a narrow-letter UTF-8 sequence, or a
//! single byte. Only those letters are written to the terminal as they are; every
//! other byte that is not printable ASCII is shown as a `\xNN` escape.

use crate::shell::at;

/// Screen cells of a single byte: printable ASCII, or a `\xNN` escape.
pub fn cell_width(c: u8) -> usize {
    if (b' '..127).contains(&c) {
        1
    } else {
        4
    }
}

/// Code points shown as themselves: narrow letters and signs (Latin, IPA, Greek,
/// Cyrillic, currency). Everything else, including combining marks, zero-width and
/// bidirectional controls and C1 controls, stays a visible `\xNN` escape.
fn narrow_letter(point: u32) -> bool {
    if point == 0x00ad || (0x0483..=0x0489).contains(&point) {
        return false; // soft hyphen and Cyrillic combining marks
    }
    (0xa0..=0x2ff).contains(&point)
        || (0x370..=0x52f).contains(&point)
        || (0x1e00..=0x1eff).contains(&point)
        || (0x20a0..=0x20bf).contains(&point)
}

/// Bytes in the glyph that starts at `text[start]`: a complete, shortest-form UTF-8
/// sequence for a narrow letter, otherwise a single byte. Valid glyphs cannot
/// overlap (they start with a lead byte and continue with continuation bytes), so
/// scanning forwards or backwards splits a line the same way.
pub fn glyph_length(text: &[u8], start: usize) -> usize {
    let lead = at(text, start);
    let (length, mut point) = match lead {
        0xc2..=0xdf => (2, u32::from(lead & 0x1f)),
        0xe0..=0xef => (3, u32::from(lead & 0x0f)),
        _ => return 1,
    };
    for i in 1..length {
        let c = at(text, start + i);
        if c & 0xc0 != 0x80 {
            return 1;
        }
        point = point << 6 | u32::from(c & 0x3f);
    }
    if length == 3 && point < 0x800 {
        return 1; // overlong
    }
    if narrow_letter(point) {
        length
    } else {
        1
    }
}

/// The glyph at `text[start]`: its bytes and the cells it occupies.
pub fn glyph(text: &[u8], start: usize) -> (usize, usize) {
    let length = glyph_length(text, start);
    (length, if length > 1 { 1 } else { cell_width(at(text, start)) })
}

/// Start of the glyph that ends at `end` (`end > 0`).
pub fn glyph_before(text: &[u8], end: usize) -> usize {
    for back in 2..=3 {
        if back > end {
            break;
        }
        if glyph_length(text, end - back) == back {
            return end - back;
        }
    }
    end - 1
}
