//! The interactive line editor (D-040). It runs only while a command is being typed
//! on a foreground controlling terminal: noncanonical, no-echo input, with the
//! saved terminal modes restored before the evaluator, traps or foreground commands
//! use the terminal. The whole draft of one command is edited, under the parser's
//! limits; the parser decides when Enter needs a continuation line.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::fd;
use sloplibc::termios::{self, Termios, ECHO, ECHONL, ICANON, IEXTEN, IXON, TCSANOW, VMIN, VTIME};

use crate::complete::complete;
use crate::display::{draw, Display, Search, QUERY_MAX};
use crate::editor_config::{self, Config};
use crate::glyph::{glyph_before, glyph_length};
use crate::history::History;
use crate::input::{poll_prompt, prompt_signal, Line, Poll, Ready};
use crate::shell::{at, Shell, INPUT_MAX, LINE_MAX, OPT_NOTIFY};
use crate::word::word_end;
use crate::{jobs, signals};

const KEY_NONE: u32 = 256;
const KEY_LEFT: u32 = 257;
const KEY_RIGHT: u32 = 258;
const KEY_UP: u32 = 259;
const KEY_DOWN: u32 = 260;
const KEY_HOME: u32 = 261;
const KEY_END: u32 = 262;
const KEY_DELETE: u32 = 263;

const CTRL_A: u32 = 1;
const CTRL_B: u32 = 2;
const CTRL_D: u32 = 4;
const CTRL_E: u32 = 5;
const CTRL_F: u32 = 6;
const CTRL_G: u32 = 7;
const BACKSPACE: u32 = 8;
const TAB: u32 = 9;
const NEWLINE: u32 = 10;
const CTRL_K: u32 = 11;
const RETURN: u32 = 13;
const CTRL_N: u32 = 14;
const CTRL_P: u32 = 16;
const CTRL_R: u32 = 18;
const CTRL_U: u32 = 21;
const CTRL_V: u32 = 22;
const ESCAPE: u32 = 27;
const DEL: u32 = 127;

/// The bytes a completion may insert at once.
const COMPLETION_MAX: usize = 512;
/// The longest prompt the editor draws; longer ones use the plain line reader.
const PROMPT_MAX: usize = 200;
/// The fewest cells a row leaves to edit in, and the most columns it uses.
const MIN_WIDTH: usize = 11;
const MAX_COLUMNS: usize = 240;

pub struct Editor {
    /// The draft of the command being typed; it never holds a NUL byte.
    pub text: Vec<u8>,
    /// The new draft, kept while history is browsed.
    draft: Vec<u8>,
    pub cursor: usize,
    draft_cursor: usize,
    /// The history entry shown, or the history length for the new draft.
    pub history_index: usize,
    /// A typed byte did not fit.
    pub overflow: bool,
    pub config: Config,
    pub history: History,
}

pub fn line_start(text: &[u8], mut cursor: usize) -> usize {
    while cursor != 0 && text[cursor - 1] != b'\n' {
        cursor -= 1;
    }
    cursor
}

pub fn line_end(text: &[u8], cursor: usize) -> usize {
    match text[cursor..].iter().position(|&c| c == b'\n') {
        Some(offset) => cursor + offset,
        None => text.len(),
    }
}

fn contains(entry: &[u8], query: &[u8]) -> bool {
    query.is_empty() || entry.windows(query.len()).any(|window| window == query)
}

/// Writes editor output to standard error.
fn show(bytes: &[u8]) -> Result<(), Errno> {
    fd::write_all(fd::STDERR, bytes)
}

/// The terminal's columns; 80 for a serial console with no reported size.
fn terminal_columns() -> usize {
    match termios::tcgetwinsize(fd::STDERR) {
        Ok(size) if size.ws_col != 0 => usize::from(size.ws_col),
        _ => 80,
    }
}

/// Saves the terminal modes of fd 0 in `saved` and switches to editing mode.
fn set_mode(saved: &mut Termios) -> Result<(), Errno> {
    *saved = termios::tcgetattr(0)?;
    let mut mode = *saved;
    mode.c_iflag &= !IXON;
    mode.c_lflag &= !(ICANON | ECHO | ECHONL | IEXTEN);
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    termios::tcsetattr(0, TCSANOW, &mode)
}

fn restore_mode(saved: &Termios) -> Result<(), Errno> {
    loop {
        match termios::tcsetattr(0, TCSANOW, saved) {
            Err(Errno::EINTR) => continue,
            other => return other,
        }
    }
}

/// CSI and SS3 keys, consumed across read boundaries. Modified or unfamiliar
/// sequences are ignored without inserting their parameter bytes as shell text.
fn decode(byte: u8, escape: &mut u8, parameter: &mut u8) -> u32 {
    if *escape == 1 && (byte == b'[' || byte == b'O') {
        *escape = 2;
        *parameter = 0;
        return KEY_NONE;
    }
    if *escape == 2 && (0x20..0x40).contains(&byte) {
        *parameter = if *parameter == 0 && (b'1'..=b'9').contains(&byte) { byte - b'0' } else { 10 };
        return KEY_NONE;
    }
    if *escape == 2 && (0x40..0x7f).contains(&byte) {
        *escape = 0;
        let p = *parameter;
        if p == 0 && (b'A'..=b'D').contains(&byte) {
            return [KEY_UP, KEY_DOWN, KEY_RIGHT, KEY_LEFT][usize::from(byte - b'A')];
        }
        if (p == 0 && byte == b'H') || (byte == b'~' && (p == 1 || p == 7)) {
            return KEY_HOME;
        }
        if (p == 0 && byte == b'F') || (byte == b'~' && (p == 4 || p == 8)) {
            return KEY_END;
        }
        return if byte == b'~' && p == 3 { KEY_DELETE } else { KEY_NONE };
    }
    *escape = u8::from(byte == 27);
    u32::from(byte)
}

impl Editor {
    /// The editor of an interactive shell, with the configuration and history of a
    /// trusted HOME.
    pub fn new(shell: &Shell) -> Editor {
        let home = editor_config::editor_home(shell);
        let config = editor_config::load(home.as_deref());
        let history = History::new(home.as_deref());
        let mut edit = Editor {
            text: Vec::new(),
            draft: Vec::new(),
            cursor: 0,
            draft_cursor: 0,
            history_index: 0,
            overflow: false,
            config,
            history,
        };
        edit.reset();
        edit
    }

    fn replace_text(&mut self, text: Vec<u8>) {
        self.text = text;
        self.cursor = self.text.len();
        self.overflow = false;
    }

    /// Starts a new, empty draft.
    pub fn reset(&mut self) {
        self.replace_text(Vec::new());
        self.history_index = self.history.len();
    }

    fn insert(&mut self, bytes: &[u8]) -> Result<(), ()> {
        if bytes.len() > INPUT_MAX.saturating_sub(self.text.len()) {
            return Err(());
        }
        self.text.splice(self.cursor..self.cursor, bytes.iter().copied());
        self.cursor += bytes.len();
        self.keep_glyph_boundary();
        Ok(())
    }

    /// An edit may join previously separate bytes across the cursor. Move past the
    /// resulting glyph so that the next movement or deletion sees it whole.
    fn keep_glyph_boundary(&mut self) {
        for back in 1..=2 {
            if back > self.cursor {
                break;
            }
            let start = self.cursor - back;
            let length = glyph_length(&self.text, start);
            if length > back {
                self.cursor = start + length;
                break;
            }
        }
    }

    /// Appends a parser-requested physical newline; fails at the length bound.
    pub fn continue_line(&mut self) -> Result<(), ()> {
        self.cursor = self.text.len();
        self.insert(b"\n")
    }

    fn erase(&mut self, from: usize, to: usize) {
        self.text.drain(from..to);
        self.cursor = from;
        self.keep_glyph_boundary();
    }

    fn remember_draft(&mut self) {
        self.draft.clone_from(&self.text);
        self.draft_cursor = self.cursor;
    }

    fn recall(&mut self, older: bool) -> Result<(), ()> {
        let count = self.history.len();
        if (older && self.history_index == 0) || (!older && self.history_index == count) {
            return Err(());
        }
        if older {
            if self.history_index == count {
                self.remember_draft();
            }
            self.history_index -= 1;
        } else {
            self.history_index += 1;
        }
        if self.history_index == count {
            let draft = core::mem::take(&mut self.draft);
            self.replace_text(draft);
            self.cursor = self.draft_cursor.min(self.text.len());
        } else {
            let entry = self.history.entries[self.history_index].clone();
            self.replace_text(entry);
        }
        Ok(())
    }

    /// Up and Down: move between physical lines, then through history.
    fn vertical(&mut self, up: bool) -> Result<(), ()> {
        let mut start = line_start(&self.text, self.cursor);
        let mut end = line_end(&self.text, self.cursor);
        let column = self.cursor - start;
        if up && start != 0 {
            end = start - 1;
            start = line_start(&self.text, end);
        } else if !up && end < self.text.len() {
            start = end + 1;
            end = line_end(&self.text, start);
        } else {
            return self.recall(up);
        }
        let target = if column < end - start { start + column } else { end };
        // The last glyph boundary at or before the target column.
        self.cursor = start;
        while self.cursor < target && self.cursor + glyph_length(&self.text, self.cursor) <= target {
            self.cursor += glyph_length(&self.text, self.cursor);
        }
        Ok(())
    }

    fn find_history(&self, search: &mut Search, mut before: usize) {
        search.matched = self.history.len();
        while before != 0 {
            before -= 1;
            if contains(&self.history.entries[before], &search.query) {
                search.matched = before;
                break;
            }
        }
    }

    fn search_key(&mut self, search: &mut Search, key: u32) -> Result<(), ()> {
        let count = self.history.len();
        match key {
            CTRL_R => {
                let before = if search.active { search.matched } else { count };
                if !search.active {
                    search.active = true;
                    search.query.clear();
                }
                self.find_history(search, before);
            }
            CTRL_G | ESCAPE => search.active = false,
            RETURN | NEWLINE => {
                if search.matched == count {
                    return Err(());
                }
                if self.history_index == count {
                    self.remember_draft();
                }
                self.history_index = search.matched;
                let entry = self.history.entries[search.matched].clone();
                self.replace_text(entry);
                search.active = false;
            }
            BACKSPACE | DEL => {
                if !search.query.is_empty() {
                    let length = glyph_before(&search.query, search.query.len());
                    search.query.truncate(length);
                }
                self.find_history(search, count);
            }
            32..=255 if search.query.len() < QUERY_MAX => {
                search.query.push(key as u8);
                self.find_history(search, count);
            }
            _ => return Err(()),
        }
        Ok(())
    }

    fn complete_at_cursor(&mut self, shell: &Shell) -> Result<(), ()> {
        let after = at(&self.text, self.cursor);
        if !word_end(after) {
            return Err(());
        }
        let addition = complete(shell, &self.text[..self.cursor], COMPLETION_MAX, after == 0 || after == b'\n');
        if addition.is_empty() {
            return Err(());
        }
        self.insert(&addition)
    }

    fn edit_key(&mut self, shell: &Shell, key: u32, suggestion: Option<&[u8]>) -> Result<(), ()> {
        match key {
            KEY_LEFT | CTRL_B => {
                if self.cursor != 0 {
                    self.cursor = glyph_before(&self.text, self.cursor);
                }
            }
            KEY_RIGHT | CTRL_F => {
                if self.cursor < self.text.len() {
                    self.cursor += glyph_length(&self.text, self.cursor);
                } else if let Some(suggestion) = suggestion {
                    return self.insert(suggestion); // only the part on the screen
                }
            }
            KEY_HOME | CTRL_A => self.cursor = line_start(&self.text, self.cursor),
            KEY_END | CTRL_E => self.cursor = line_end(&self.text, self.cursor),
            KEY_UP | KEY_DOWN => return self.vertical(key == KEY_UP),
            CTRL_P | CTRL_N => return self.recall(key == CTRL_P),
            DEL | BACKSPACE => {
                if self.cursor != 0 {
                    self.erase(glyph_before(&self.text, self.cursor), self.cursor);
                }
            }
            KEY_DELETE | CTRL_D => {
                if self.cursor < self.text.len() {
                    self.erase(self.cursor, self.cursor + glyph_length(&self.text, self.cursor));
                }
            }
            CTRL_U => self.erase(line_start(&self.text, self.cursor), self.cursor),
            CTRL_K => self.erase(self.cursor, line_end(&self.text, self.cursor)),
            TAB => return self.complete_at_cursor(shell),
            32..=255 => {
                let inserted = self.insert(&[key as u8]);
                self.overflow |= inserted.is_err();
                return inserted;
            }
            _ => {}
        }
        Ok(())
    }

    /// The bytes before the cursor are an unfinished UTF-8 sequence (its lead byte
    /// and fewer continuation bytes than it announces), most likely mid-keystroke.
    fn utf8_pending(&self) -> bool {
        let mut continuations = 0;
        while continuations < 2
            && continuations < self.cursor
            && self.text[self.cursor - 1 - continuations] & 0xc0 == 0x80
        {
            continuations += 1;
        }
        if continuations == self.cursor {
            return false;
        }
        let length = match self.text[self.cursor - 1 - continuations] {
            0xc2..=0xdf => 2,
            0xe0..=0xef => 3,
            _ => 0,
        };
        continuations + 1 < length
    }

    fn finish(&self) -> Line {
        if self.overflow || self.text.split(|&c| c == b'\n').any(|line| line.len() > LINE_MAX) {
            return Line::TooLong;
        }
        Line::Ok
    }

    /// Reads and edits one submission of the draft at `prompt`. `Line::NoEditor`
    /// means the terminal cannot be put into editing mode.
    pub fn read(&mut self, shell: &mut Shell, prompt: &[u8]) -> Line {
        let mut saved = Termios { c_iflag: 0, c_oflag: 0, c_cflag: 0, c_lflag: 0, c_line: 0, c_cc: [0; termios::NCCS] };
        if prompt.len() > PROMPT_MAX {
            return Line::NoEditor(Errno::EINVAL);
        }
        if let Err(error) = set_mode(&mut saved) {
            return Line::NoEditor(error);
        }
        let mut active = true;
        let result = self.read_keys(shell, prompt, &mut saved, &mut active);
        if active {
            if let Err(error) = restore_mode(&saved) {
                return Line::IoError(error);
            }
        }
        result
    }

    fn read_keys(&mut self, shell: &mut Shell, prompt: &[u8], saved: &mut Termios, active: &mut bool) -> Line {
        let mut literal = false;
        let mut redraw_pending = false;
        let mut escape = 0u8;
        let mut parameter = 0u8;
        let mut search = Search { query: Vec::new(), matched: 0, active: false };
        // Clamp so a row always leaves MIN_WIDTH cells to edit in; on a terminal
        // narrower than that the row wraps.
        let columns = terminal_columns().min(MAX_COLUMNS).max(prompt.len() + 1 + MIN_WIDTH);
        let mut display =
            Display { prompt, columns, tail_room: columns.saturating_sub(prompt.len() + 1), suggestion: None };
        let fast_echo = !self.config.highlight && !self.config.suggestions;

        if let Err(error) = show(prompt) {
            return Line::IoError(error);
        }
        loop {
            if poll_prompt(shell) == Poll::Signal {
                let mut redraw = false;
                match prompt_event(shell, saved, active, prompt, &mut redraw) {
                    Ok(Ready::Input) => {}
                    Ok(Ready::Exit) => return Line::Eof,
                    Ok(Ready::Interrupted) => return Line::Interrupted,
                    Err(error) => return Line::IoError(error),
                }
                if redraw {
                    if let Err(error) = draw(self, &mut display, &search, true) {
                        return Line::IoError(error);
                    }
                    redraw_pending = false;
                }
                continue;
            }
            let mut byte = [0u8; 1];
            match fd::read(0, &mut byte) {
                Err(Errno::EINTR) => continue,
                Err(error) => return Line::IoError(error),
                Ok(0) => return Line::Eof,
                Ok(_) => {}
            }
            let key = decode(byte[0], &mut escape, &mut parameter);
            if key == KEY_NONE {
                continue;
            }
            // Finish a multi-byte keystroke without flashing partial escapes. If
            // another key arrives instead, show the bytes already in the draft before
            // echoing it, submitting, or consulting a visible suggestion.
            if redraw_pending && !(0x80..=0xbf).contains(&key) {
                if let Err(error) = draw(self, &mut display, &search, true) {
                    return Line::IoError(error);
                }
                redraw_pending = false;
            }
            let changed;
            if search.active || key == CTRL_R {
                changed = self.search_key(&mut search, key);
            } else if key == RETURN || key == NEWLINE {
                if display.suggestion.is_some() {
                    if let Err(error) = draw(self, &mut display, &search, false) {
                        return Line::IoError(error);
                    }
                }
                let result = self.finish();
                if let Err(error) = show(b"\n") {
                    return Line::IoError(error);
                }
                return result;
            } else if key == CTRL_D
                && self.cursor == self.text.len()
                && matches!(self.text.last(), None | Some(&b'\n'))
            {
                return Line::Eof;
            } else if literal && key == TAB {
                changed = self.insert(b"\t");
                literal = false;
            } else if key == CTRL_V {
                literal = true; // Ctrl-V Tab: a literal tab (e.g. <<- bodies)
                continue;
            } else {
                literal = false;
                let suggestion = display.suggestion.and_then(|shown| {
                    let end = shown.offset.checked_add(shown.length)?;
                    self.history.entries.get(shown.entry).and_then(|entry| entry.get(shown.offset..end)).map(<[u8]>::to_vec)
                });
                // Ctrl-Space or Ctrl-@ sends NUL: nothing is inserted, so it must not
                // cause the visible line to be rejected later either.
                changed = if key == 0 { Err(()) } else { self.edit_key(shell, key, suggestion.as_deref()) };
                if changed.is_ok() && (0x80..=0xff).contains(&key) && self.utf8_pending() {
                    redraw_pending = true;
                    continue;
                }
                if fast_echo && changed.is_ok() && (32..127).contains(&key) && display.tail_room != 0 {
                    if let Err(error) = show(&[key as u8]) {
                        return Line::IoError(error);
                    }
                    display.tail_room -= 1;
                    continue;
                }
            }
            if changed.is_err() {
                if let Err(error) = show(b"\x07") {
                    return Line::IoError(error);
                }
            }
            if let Err(error) = draw(self, &mut display, &search, true) {
                return Line::IoError(error);
            }
            redraw_pending = false;
        }
    }
}

/// A signal at the prompt. A trap runs with the original terminal modes, even if it
/// runs `read`, starts a foreground job, or replaces the shell with `exec`.
fn prompt_event(
    shell: &mut Shell,
    saved: &mut Termios,
    active: &mut bool,
    prompt: &[u8],
    redraw: &mut bool,
) -> Result<Ready, Errno> {
    let received = signals::read(shell);
    let trap = signals::trap_pending(shell) != 0;
    if trap {
        restore_mode(saved)?;
        *active = false;
        show(b"\n")?;
    }
    let action = prompt_signal(shell, received);
    if action != Ready::Input {
        return Ok(action);
    }
    if trap {
        set_mode(saved)?;
        *active = true;
        show(b"\n")?;
    }
    let notified =
        shell.option(OPT_NOTIFY) && signals::child_changed(received) && jobs::notify(shell, Some(b"\n")) > 0;
    *redraw = trap || notified;
    if *redraw {
        show(prompt)?;
    }
    Ok(Ready::Input)
}
