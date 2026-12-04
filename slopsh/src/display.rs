//! Drawing the editor's row (D-040, D-042). The editable buffer can be much larger
//! than the screen: one physical line is shown at a time in a horizontal window,
//! and the last cell is reserved to avoid wrapping. Arbitrary bytes (including from
//! history files) never become terminal controls.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd;

use crate::editor::{line_end, line_start, Editor};
use crate::highlight::{highlight, Style};
use crate::shell::{at, decimal, LINE_MAX};

/// A history suffix offered after the cursor: `history.entries[entry][offset..]`.
#[derive(Clone, Copy)]
pub struct Suggestion {
    pub entry: usize,
    pub offset: usize,
}

pub struct Display<'p> {
    pub prompt: &'p [u8],
    pub columns: usize,
    /// Cells left for appending to the visible last line.
    pub tail_room: usize,
    /// The suggestion actually shown on this row.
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

pub fn cell_width(c: u8) -> usize {
    if (b' '..127).contains(&c) {
        1
    } else {
        4
    }
}

/// Appends `c` as the terminal should show it; returns its cells.
fn render_byte(row: &mut Vec<u8>, c: u8) -> usize {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    if cell_width(c) == 1 {
        row.push(c);
        return 1;
    }
    row.extend_from_slice(&[b'\\', b'x', HEX[usize::from(c >> 4)], HEX[usize::from(c & 15)]]);
    4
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
            return Some(Suggestion { entry: index, offset: length });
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

/// Appends `row` with the escape sequences of its styles.
fn paint(out: &mut Vec<u8>, row: &[u8], styles: &[Style]) {
    let mut style = Style::Plain;
    for (&c, &wanted) in row.iter().zip(styles) {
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
    let mut row: Vec<u8> = Vec::with_capacity(256);
    let prompt = display.prompt.len();
    let width = display.columns.saturating_sub(prompt + 1);
    let mut suggestion = None;
    display.suggestion = None;
    let text: &[u8];
    let cursor;
    if search.active {
        let count = edit.history.len();
        let name: &[u8] = if search.matched == count { b"no match: " } else { b"search: " };
        let limit = width / 2;
        if name.len() <= limit {
            row.extend_from_slice(name);
        }
        // Keep the tail of a long query visible, reserving room for the preview.
        let mut start = search.query.len();
        let mut query_cells = 0;
        while start != 0 && query_cells + cell_width(search.query[start - 1]) < limit - row.len() {
            start -= 1;
            query_cells += cell_width(search.query[start]);
        }
        for &c in &search.query[start..] {
            render_byte(&mut row, c);
        }
        if row.len() < limit {
            row.push(b' ');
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
                row.extend_from_slice(&label);
            }
        } else if show_suggestion {
            suggestion = history_suffix(edit);
        }
    }
    let mut styles: Vec<Style> = Vec::with_capacity(256);
    styles.resize(row.len(), Style::Plain);

    let count = row.len();
    let mut input_width = width.saturating_sub(count);
    if suggestion.is_some() && input_width >= 16 {
        input_width -= input_width / 4; // leave a preview visible on long rows
    }
    let mut start = cursor;
    let mut before = 0;
    while start != 0 && text[start - 1] != b'\n' {
        let cells = cell_width(text[start - 1]);
        if cells > input_width - before {
            break;
        }
        before += cells;
        start -= 1;
    }
    let mut position = count + before;
    let mut end = start;
    let mut remaining = input_width;
    while end < text.len() && text[end] != b'\n' && cell_width(text[end]) <= remaining {
        remaining -= cell_width(text[end]);
        end += 1;
    }
    let mut syntax = Vec::new();
    syntax.resize(end - start, Style::Plain);
    if edit.config.highlight && !search.active {
        highlight(text, start, end, &mut syntax);
    }
    for (&c, &style) in text[start..end].iter().zip(&syntax) {
        let cells = render_byte(&mut row, c);
        styles.resize(styles.len() + cells, style);
    }
    if let Some(shown) = suggestion {
        let bytes = edit.history.entries.get(shown.entry).and_then(|entry| entry.get(shown.offset..)).unwrap_or(&[]);
        for &c in bytes {
            if cell_width(c) > width.saturating_sub(row.len()) {
                break;
            }
            let cells = render_byte(&mut row, c);
            styles.resize(styles.len() + cells, Style::Dim);
            display.suggestion = Some(shown);
        }
    }

    let mut out = Vec::with_capacity(row.len() + 64);
    out.push(b'\r');
    move_to(&mut out, prompt + 1);
    out.extend_from_slice(b"\x1b[K");
    paint(&mut out, &row, &styles);
    if search.active {
        position = row.len();
    }
    if position != row.len() {
        move_to(&mut out, prompt + position + 1);
    }
    fd::write_all(fd::STDERR, &out)?;
    display.tail_room =
        if !search.active && edit.cursor == edit.text.len() { width.saturating_sub(row.len()) } else { 0 };
    Ok(())
}
