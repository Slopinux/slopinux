//! Drawing the editor's row (D-040, D-042). The editable buffer can be much larger
//! than the screen: one physical line is shown at a time in a horizontal window,
//! and the last cell is reserved to avoid wrapping. Arbitrary bytes (including from
//! history files) never become terminal controls: only narrow-letter UTF-8 glyphs
//! are written as they are.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd;

use crate::editor::{line_end, line_start, Editor};
use crate::glyph::{glyph, glyph_before};
use crate::highlight::{highlight, Style};
use crate::shell::{at, decimal, LINE_MAX};

/// A history suffix offered after the cursor: `length` bytes of
/// `history.entries[entry][offset..]` are on the screen.
#[derive(Clone, Copy)]
pub struct Suggestion {
    pub entry: usize,
    pub offset: usize,
    pub length: usize,
}

pub struct Display<'p> {
    pub prompt: &'p [u8],
    pub columns: usize,
    /// Cells left for appending to the visible last line.
    pub tail_room: usize,
    /// The suggestion shown on this row, and how much of it is visible.
    pub suggestion: Option<Suggestion>,
}

/// Reverse incremental search (Ctrl-R).
pub struct Search {
    pub query: Vec<u8>,
    /// The matching entry, or the history length for none.
    pub matched: usize,
    pub active: bool,
}

/// The longest search query.
pub const QUERY_MAX: usize = 256;

/// The bytes of the row, their styles, and the screen cells they occupy.
struct Row {
    bytes: Vec<u8>,
    styles: Vec<Style>,
    cells: usize,
}

impl Row {
    /// Plain text whose bytes are cells (labels, the search prompt).
    fn plain(&mut self, text: &[u8]) {
        self.bytes.extend_from_slice(text);
        self.styles.resize(self.bytes.len(), Style::Plain);
        self.cells += text.len();
    }

    /// One glyph of `length` bytes at the start of `text`: a UTF-8 letter as it is,
    /// a single byte as itself or as a `\xNN` escape.
    fn glyph(&mut self, text: &[u8], length: usize, cells: usize, style: Style) {
        const HEX: &[u8; 16] = b"0123456789abcdef";
        let c = at(text, 0);
        if length > 1 || (b' '..127).contains(&c) {
            self.bytes.extend_from_slice(text.get(..length).unwrap_or(&[]));
        } else {
            self.bytes.extend_from_slice(&[b'\\', b'x', HEX[usize::from(c >> 4)], HEX[usize::from(c & 15)]]);
        }
        self.styles.resize(self.bytes.len(), style);
        self.cells += cells;
    }
}

/// The newest history entry that extends the draft's current line, while the cursor
/// is at the end of a new draft.
fn history_suffix(edit: &Editor) -> Option<Suggestion> {
    let length = edit.text.len();
    if !edit.config.suggestions || edit.cursor != length || edit.overflow || edit.history_index != edit.history.len()
    {
        return None;
    }
    let start = line_start(&edit.text, edit.cursor);
    let line = &edit.text[start..];
    if line.iter().all(|&c| c == b' ' || c == b'\t') || line.len() >= LINE_MAX {
        return None;
    }
    for (index, entry) in edit.history.entries.iter().enumerate().rev() {
        let Some(suffix) = entry.strip_prefix(edit.text.as_slice()) else {
            continue;
        };
        if !suffix.is_empty() && !suffix.contains(&b'\n') && suffix.len() <= LINE_MAX - line.len() {
            return Some(Suggestion { entry: index, offset: length, length: 0 });
        }
    }
    None
}

fn mode(style: Style) -> &'static [u8] {
    match style {
        Style::Plain => b"\x1b[0m",
        Style::Quote => b"\x1b[33m",
        Style::Operator => b"\x1b[36m",
        Style::Dim => b"\x1b[2m",
    }
}

/// Appends the row with the escape sequences of its styles.
fn paint(out: &mut Vec<u8>, row: &Row) {
    let mut style = Style::Plain;
    for (&c, &wanted) in row.bytes.iter().zip(&row.styles) {
        if wanted != style {
            if style != Style::Plain {
                out.extend_from_slice(mode(Style::Plain));
            }
            style = wanted;
            if style != Style::Plain {
                out.extend_from_slice(mode(style));
            }
        }
        out.push(c);
    }
    if style != Style::Plain {
        out.extend_from_slice(mode(Style::Plain));
    }
}

/// Appends `ESC [ column G`.
fn move_to(out: &mut Vec<u8>, column: usize) {
    out.extend_from_slice(b"\x1b[");
    out.extend_from_slice(&decimal(column as i64));
    out.push(b'G');
}

/// Redraws the row after the prompt: the search or the current physical line (with
/// its number when a later line follows), and a suggestion if `show_suggestion`.
pub fn draw(edit: &Editor, display: &mut Display, search: &Search, show_suggestion: bool) -> Result<(), Errno> {
    let mut row = Row { bytes: Vec::with_capacity(256), styles: Vec::with_capacity(256), cells: 0 };
    let prompt = display.prompt.len();
    let width = display.columns.saturating_sub(prompt + 1); // read: at least MIN_WIDTH
    let mut suggestion = None;
    display.suggestion = None;
    let text: &[u8];
    let cursor;
    if search.active {
        let count = edit.history.len();
        let name: &[u8] = if search.matched == count { b"no match: " } else { b"search: " };
        let limit = width / 2;
        if name.len() <= limit {
            row.plain(name);
        }
        // Keep the tail of a long query visible, reserving room for the preview.
        let query = &search.query;
        let mut start = query.len();
        let mut query_cells = 0;
        while start != 0 {
            let previous = glyph_before(query, start);
            let (_, cells) = glyph(query, previous);
            if query_cells + cells >= limit - row.cells {
                break;
            }
            query_cells += cells;
            start = previous;
        }
        while start < query.len() {
            let (length, cells) = glyph(query, start);
            row.glyph(&query[start..], length, cells, Style::Plain);
            start += length;
        }
        if row.cells < limit {
            row.plain(b" ");
        }
        text = edit.history.entries.get(search.matched).map_or(&[][..], |entry| entry.as_slice());
        cursor = 0;
    } else {
        text = &edit.text;
        cursor = edit.cursor;
        if at(text, line_end(text, cursor)) == b'\n' {
            let number = 1 + text[..cursor].iter().filter(|&&c| c == b'\n').count();
            let mut label = Vec::new();
            label.push(b'[');
            label.extend_from_slice(&decimal(number as i64));
            label.extend_from_slice(b"] ");
            if label.len() < width {
                row.plain(&label);
            }
        } else if show_suggestion {
            suggestion = history_suffix(edit);
        }
    }

    let mut input_width = width.saturating_sub(row.cells);
    if suggestion.is_some() && input_width >= 16 {
        input_width -= input_width / 4; // leave a preview visible on long rows
    }
    let mut start = cursor;
    let mut before = 0;
    while start != 0 && text[start - 1] != b'\n' {
        let previous = glyph_before(text, start);
        let (_, cells) = glyph(text, previous);
        if cells > input_width - before {
            break;
        }
        before += cells;
        start = previous;
    }
    let mut position = row.cells + before;
    let mut end = start;
    let mut remaining = input_width;
    while end < text.len() && text[end] != b'\n' {
        let (length, cells) = glyph(text, end);
        if cells > remaining {
            break;
        }
        remaining -= cells;
        end += length;
    }
    let mut syntax = Vec::new();
    syntax.resize(end - start, Style::Plain);
    if edit.config.highlight && !search.active {
        highlight(text, start, end, &mut syntax);
    }
    let mut i = start;
    while i < end {
        let (length, cells) = glyph(text, i);
        row.glyph(&text[i..], length, cells, syntax[i - start]);
        i += length;
    }
    if let Some(mut shown) = suggestion {
        let bytes = edit.history.entries.get(shown.entry).and_then(|entry| entry.get(shown.offset..)).unwrap_or(&[]);
        while shown.length < bytes.len() {
            let (length, cells) = glyph(bytes, shown.length);
            if cells > width.saturating_sub(row.cells) {
                break;
            }
            row.glyph(&bytes[shown.length..], length, cells, Style::Dim);
            shown.length += length;
        }
        if shown.length != 0 {
            display.suggestion = Some(shown);
        }
    }

    let mut out = Vec::with_capacity(row.bytes.len() + 64);
    out.push(b'\r');
    move_to(&mut out, prompt + 1);
    out.extend_from_slice(b"\x1b[K");
    paint(&mut out, &row);
    if search.active {
        position = row.cells;
    }
    if position != row.cells {
        move_to(&mut out, prompt + position + 1);
    }
    fd::write_all(fd::STDERR, &out)?;
    display.tail_room =
        if !search.active && edit.cursor == edit.text.len() { width.saturating_sub(row.cells) } else { 0 };
    Ok(())
}
