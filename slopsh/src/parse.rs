//! Grammar of one complete command (it may span physical lines):
//!
//! ```text
//!   list     := linebreak [and_or (separator and_or)* [';']] linebreak
//!   and_or   := pipeline (('&&' | '||') linebreak pipeline)*
//!   pipeline := ['!'] command ('|' linebreak command)*
//!   command  := simple | compound redirect* | NAME '(' ')' linebreak compound
//!   separator:= ';' | newline
//! ```
//!
//! A list ends at the end of the text, ')', ';;' or a reserved word that closes a
//! compound command; the caller decides which of those it accepts. Here-document
//! bodies are read at the newline that follows their command.

use alloc::rc::Rc;
use alloc::vec::Vec;
use core::cell::Cell;

use sloplibc::global::Global;

use crate::ast::{Command, Connector, HeredocBody, Kind, List, Pipeline, Redirect, RedirectOp, Word};
use crate::shell::{at, one_of, starts, FD_MAX, NESTING_MAX, WORDS_MAX};
use crate::word::{check_heredoc, name_char, name_start, scan_word, syntax, word_end, SyntaxError};

const TERMINATORS: [&[u8]; 8] = [b"then", b"elif", b"else", b"fi", b"do", b"done", b"esac", b"}"];

const UNSUPPORTED_WORDS: [&[u8]; 8] = [b"in", b"function", b"select", b"let", b"const", b"fn", b"try", b"catch"];

/// A cursor after a successful step, or the error.
pub type Step<T> = Result<T, SyntaxError>;

pub fn fail<T>(at: usize, message: &'static str, incomplete: bool) -> Step<T> {
    Err(syntax(at, message, incomplete))
}

/// A here-document whose body has not been read yet.
struct Pending {
    body: Rc<Cell<HeredocBody>>,
    /// After quote removal.
    delimiter: Vec<u8>,
    strip_tabs: bool,
    literal: bool,
    operand: usize,
}

pub struct Parser<'t> {
    pub text: &'t [u8],
    pending: Vec<Pending>,
}

/// A descriptor number written in a redirection: 0 to `FD_MAX`.
pub fn fd_number(text: &[u8]) -> Option<i32> {
    if text.is_empty() {
        return None;
    }
    let mut number = 0;
    for &c in text {
        if !c.is_ascii_digit() {
            return None;
        }
        number = number * 10 + i32::from(c - b'0');
        if number > FD_MAX {
            return None;
        }
    }
    Some(number)
}

/// Blanks, plus backslash-newline line continuations.
fn skip_blanks(text: &[u8], mut cursor: usize) -> usize {
    loop {
        let c = at(text, cursor);
        if c == b' ' || c == b'\t' {
            cursor += 1;
        } else if c == b'\\' && at(text, cursor + 1) == b'\n' {
            cursor += 2;
        } else {
            return cursor;
        }
    }
}

/// Blanks and a comment, which runs to the end of the physical line.
pub fn gap(text: &[u8], cursor: usize) -> usize {
    let mut cursor = skip_blanks(text, cursor);
    if at(text, cursor) == b'#' {
        while at(text, cursor) != 0 && at(text, cursor) != b'\n' {
            cursor += 1;
        }
    }
    cursor
}

/// The end of `keyword` if it stands as an unquoted word at `cursor`.
pub fn keyword(text: &[u8], cursor: usize, keyword: &[u8]) -> Option<usize> {
    if !starts(text, cursor, keyword) || !word_end(at(text, cursor + keyword.len())) {
        return None;
    }
    Some(cursor + keyword.len())
}

fn any_keyword(text: &[u8], cursor: usize, words: &[&'static [u8]]) -> Option<&'static [u8]> {
    words.iter().copied().find(|word| keyword(text, cursor, word).is_some())
}

pub fn command_end(c: u8) -> bool {
    c == 0 || one_of(c, b";|&\n)")
}

pub fn list_end(text: &[u8], cursor: usize) -> bool {
    let c = at(text, cursor);
    c == 0
        || c == b')'
        || (c == b';' && at(text, cursor + 1) == b';')
        || any_keyword(text, cursor, &TERMINATORS).is_some()
}

impl<'t> Parser<'t> {
    pub fn new(text: &'t [u8]) -> Parser<'t> {
        Parser { text, pending: Vec::new() }
    }

    fn read_heredoc(&self, cursor: &mut usize, pending: &Pending) -> Step<()> {
        let text = self.text;
        let start = *cursor;
        let mut line = start;
        loop {
            let mut compare = line;
            if pending.strip_tabs {
                while at(text, compare) == b'\t' {
                    compare += 1;
                }
            }
            let end = match text.get(line..).and_then(|rest| rest.iter().position(|&c| c == b'\n')) {
                Some(offset) => line + offset,
                None => text.len().max(line),
            };
            if end - compare == pending.delimiter.len() && text[compare..end] == pending.delimiter[..] {
                pending.body.set(HeredocBody { start, len: line - start });
                *cursor = if at(text, end) == b'\n' { end + 1 } else { end };
                break;
            }
            if at(text, end) == 0 {
                return fail(pending.operand, "unterminated here-document", true);
            }
            line = end + 1;
        }
        if pending.literal {
            return Ok(());
        }
        // Expansions in the body are checked now, like those in words.
        let body = pending.body.get();
        match check_heredoc(text, body.start, body.len) {
            Some(error) => fail(error.at, error.message, false),
            None => Ok(()),
        }
    }

    /// Consumes the newline at `cursor` and the bodies of pending here-documents.
    fn newline(&mut self, cursor: usize) -> Step<usize> {
        let mut cursor = cursor + 1;
        let pending = core::mem::take(&mut self.pending);
        for item in &pending {
            self.read_heredoc(&mut cursor, item)?;
        }
        Ok(cursor)
    }

    pub fn linebreaks(&mut self, cursor: usize) -> Step<usize> {
        let mut cursor = cursor;
        loop {
            cursor = gap(self.text, cursor);
            if at(self.text, cursor) != b'\n' {
                return Ok(cursor);
            }
            cursor = self.newline(cursor)?;
        }
    }

    /// The delimiter is the operand word after quote removal, without expansion.
    fn queue_heredoc(&mut self, redirect: &mut Redirect) -> Step<()> {
        let word = redirect.operand;
        if self.pending.len() == WORDS_MAX {
            return fail(word.start, "too many here-documents", false);
        }
        let bytes = &self.text[word.start..word.start + word.len];
        let mut delimiter = Vec::with_capacity(bytes.len());
        let mut quote = 0u8;
        let mut i = 0;
        while i < bytes.len() {
            let mut c = bytes[i];
            i += 1;
            if c == quote {
                quote = 0;
                continue;
            }
            if quote == 0 && (c == b'\'' || c == b'"') {
                quote = c;
                redirect.body_literal = true;
                continue;
            }
            if quote != b'\'' && c == b'\\' && i < bytes.len() {
                redirect.body_literal = true;
                c = bytes[i];
                i += 1;
            }
            delimiter.push(c);
        }
        let body = Rc::new(Cell::new(HeredocBody::default()));
        redirect.body = Some(body.clone());
        self.pending.push(Pending {
            body,
            delimiter,
            strip_tabs: redirect.strip_tabs,
            literal: redirect.body_literal,
            operand: word.start,
        });
        Ok(())
    }

    /// A redirection at `cursor`: the cursor after it, or `cursor` itself and
    /// `None` when there is none.
    fn scan_redirect(&self, cursor: usize) -> Step<(usize, Option<Redirect>)> {
        let text = self.text;
        let start = cursor;
        let mut cursor = cursor;
        while at(text, cursor).is_ascii_digit() {
            cursor += 1;
        }
        let op = at(text, cursor);
        if op != b'<' && op != b'>' {
            return Ok((start, None));
        }
        let fd = if cursor == start {
            Some(if op == b'<' { 0 } else { 1 })
        } else {
            fd_number(&text[start..cursor])
        };
        cursor += 1;
        let Some(fd) = fd else {
            return fail(start, "file descriptor outside 0..9", false);
        };
        let mut redirect = Redirect {
            op: if op == b'<' { RedirectOp::Read } else { RedirectOp::Write },
            fd,
            operand: Word::default(),
            body: None,
            body_literal: false,
            strip_tabs: false,
        };
        let next = at(text, cursor);
        if next == b'&' {
            redirect.op = if op == b'<' { RedirectOp::DupIn } else { RedirectOp::DupOut };
            cursor += 1;
        } else if op == b'>' && next == b'>' {
            redirect.op = RedirectOp::Append;
            cursor += 1;
        } else if op == b'>' && next == b'|' {
            redirect.op = RedirectOp::Clobber; // `>|`: overwrite even with `set -C`
            cursor += 1;
        } else if op == b'<' && next == b'<' {
            redirect.op = RedirectOp::Heredoc;
            cursor += 1;
            if at(text, cursor) == b'-' {
                redirect.strip_tabs = true;
                cursor += 1;
            }
        }
        cursor = skip_blanks(text, cursor);
        let c = at(text, cursor);
        if command_end(c) || one_of(c, b"#<>(") {
            return fail(start, "expected redirection operand", false);
        }
        redirect.operand = scan_word(text, &mut cursor)?;
        Ok((cursor, Some(redirect)))
    }

    /// Queues the here-documents of redirections that were just stored.
    fn store_redirects(&mut self, redirects: &mut [Redirect]) -> Step<()> {
        for redirect in redirects.iter_mut() {
            if redirect.op == RedirectOp::Heredoc {
                self.queue_heredoc(redirect)?;
            }
        }
        Ok(())
    }

    /// Redirections after a compound command.
    pub fn redirects(&mut self, cursor: usize, redirects: &mut Vec<Redirect>) -> Step<usize> {
        let mut cursor = cursor;
        loop {
            cursor = gap(self.text, cursor);
            if redirects.len() == WORDS_MAX {
                return fail(cursor, "too many words and redirections", false);
            }
            let (next, redirect) = self.scan_redirect(cursor)?;
            match redirect {
                Some(redirect) => redirects.push(redirect),
                None => break,
            }
            cursor = next;
        }
        self.store_redirects(redirects)?;
        if !command_end(at(self.text, cursor)) && !list_end(self.text, cursor) {
            return fail(cursor, "expected a separator after a compound command", false);
        }
        Ok(cursor)
    }

    fn parse_simple(&mut self, cursor: usize) -> Step<(usize, Command)> {
        let text = self.text;
        let mut cursor = cursor;
        let mut words: Vec<Word> = Vec::new();
        let mut redirects: Vec<Redirect> = Vec::new();
        let mut assignments = 0;
        let mut naming = true; // still in the leading NAME=VALUE words
        while !command_end(at(text, cursor)) {
            if words.len() + redirects.len() == WORDS_MAX {
                return fail(cursor, "too many words and redirections", false);
            }
            let (next, redirect) = self.scan_redirect(cursor)?;
            if let Some(redirect) = redirect {
                redirects.push(redirect);
                cursor = gap(text, next);
                continue;
            }
            let word = scan_word(text, &mut cursor)?;
            // After the command name, NAME=VALUE is an ordinary argument.
            if naming && word.name_len != 0 {
                assignments += 1;
            } else {
                naming = false;
            }
            words.push(word);
            cursor = gap(text, cursor);
        }
        if words.is_empty() && redirects.is_empty() {
            return fail(cursor, "expected command", at(text, cursor) == 0);
        }
        self.store_redirects(&mut redirects)?;
        Ok((cursor, Command { kind: Kind::Simple { words, assignments }, redirects }))
    }

    fn plain_name(&self, word: &Word) -> bool {
        let bytes = &self.text[word.start..word.start + word.len];
        name_start(at(bytes, 0)) && bytes.iter().skip(1).all(|&c| name_char(c))
    }

    fn parse_command(&mut self, cursor: usize) -> Step<(usize, Command)> {
        let text = self.text;
        let (next, compound) = self.compound(cursor)?;
        if let Some(command) = compound {
            return Ok((next, command));
        }
        let word = any_keyword(text, cursor, &TERMINATORS);
        if word.is_some()
            || keyword(text, cursor, b"!").is_some()
            || any_keyword(text, cursor, &UNSUPPORTED_WORDS).is_some()
        {
            let message = if word.is_some() { "unexpected reserved word" } else { "reserved word is not supported" };
            return fail(cursor, message, false);
        }
        // NAME() starts a function definition.
        if !word_end(at(text, cursor)) {
            let mut after = cursor;
            if let Ok(name) = scan_word(text, &mut after) {
                if self.plain_name(&name) && at(text, gap(text, after)) == b'(' {
                    return self.function(gap(text, after), name);
                }
            }
        }
        self.parse_simple(cursor)
    }

    fn parse_pipeline(&mut self, cursor: usize, connector: Connector) -> Step<(usize, Pipeline)> {
        let text = self.text;
        let mut pipeline =
            Pipeline { commands: Vec::new(), connector, negated: false, background: false, text: cursor, text_end: cursor };
        let mut cursor = cursor;
        if let Some(bang) = keyword(text, cursor, b"!") {
            pipeline.negated = true;
            cursor = gap(text, bang);
        }
        loop {
            let (next, command) = self.parse_command(cursor)?;
            pipeline.commands.push(command);
            pipeline.text_end = next;
            cursor = gap(text, next);
            if at(text, cursor) != b'|' || at(text, cursor + 1) == b'|' {
                break;
            }
            let after = at(text, cursor + 1);
            if after == b'>' || after == b'&' {
                return fail(cursor, "unsupported pipeline operator", false);
            }
            if pipeline.commands.len() == WORDS_MAX {
                return fail(cursor, "too many pipeline stages", false);
            }
            cursor = self.linebreaks(cursor + 1)?;
            if at(text, cursor) == 0 {
                return fail(cursor, "expected command after '|'", true);
            }
        }
        Ok((cursor, pipeline))
    }

    pub fn list(&mut self, cursor: usize) -> Step<(usize, List)> {
        let text = self.text;
        let mut connector = Connector::Then;
        let mut list: List = Vec::new();
        let mut cursor = self.linebreaks(cursor)?;
        loop {
            if connector == Connector::Then && list_end(text, cursor) {
                return Ok((cursor, list));
            }
            let (next, pipeline) = self.parse_pipeline(cursor, connector)?;
            list.push(pipeline);
            cursor = next;
            let c = at(text, cursor);
            let c1 = at(text, cursor + 1);
            if (c == b'&' && c1 == b'&') || (c == b'|' && c1 == b'|') {
                connector = if c == b'&' { Connector::And } else { Connector::Or };
                cursor = self.linebreaks(cursor + 2)?;
                if at(text, cursor) == 0 {
                    let message =
                        if connector == Connector::And { "expected command after '&&'" } else { "expected command after '||'" };
                    return fail(cursor, message, true);
                }
                continue;
            }
            connector = Connector::Then;
            // `&` ends an and-or list like `;` and runs the whole list in the background.
            if c == b'&' {
                if let Some(last) = list.last_mut() {
                    last.background = true;
                }
            }
            if (c == b';' && c1 != b';') || c == b'&' {
                cursor = gap(text, cursor + 1);
                if at(text, cursor) == b';' && at(text, cursor + 1) != b';' {
                    return fail(cursor, "expected command", false);
                }
                cursor = self.linebreaks(cursor)?;
            } else if c == b'\n' {
                cursor = self.linebreaks(cursor)?;
            } else if !list_end(text, cursor) {
                return fail(cursor, "unsupported operator", false);
            }
        }
    }
}

/// Nested parses: one per level of command substitution.
static DEPTH: Global<usize> = Global::new(0);

/// Parses a list from `start`. Nested: a command substitution's body, which must
/// end at its ')'; returns the list and where it ended.
fn parse_top(text: &[u8], start: usize, nested: bool) -> Step<(List, usize)> {
    if DEPTH.with(|depth| *depth) > NESTING_MAX {
        return fail(start, "command substitution nested too deeply", false);
    }
    DEPTH.with(|depth| *depth += 1);
    let mut parser = Parser::new(text);
    let result = parser.list(start);
    DEPTH.with(|depth| *depth -= 1);
    let (cursor, list) = result?;
    let c = at(text, cursor);
    if c == 0 {
        if let Some(pending) = parser.pending.first() {
            return fail(pending.operand, "unterminated here-document", true);
        }
    }
    if nested {
        if c == 0 {
            return fail(start.saturating_sub(2), "unclosed command substitution", true);
        }
        if c == b')' {
            if let Some(pending) = parser.pending.first() {
                return fail(
                    pending.operand,
                    "a here-document in $(...) must have its body before the closing ')'",
                    false,
                );
            }
            return Ok((list, cursor));
        }
    } else if c == 0 {
        return Ok((list, cursor));
    }
    if c == b')' {
        return fail(cursor, "unexpected ')'", false);
    }
    if c == b';' {
        return fail(cursor, "unexpected ';;'", false);
    }
    fail(cursor, "unexpected reserved word", false)
}

/// Parses one complete command.
pub fn parse(text: &[u8]) -> Step<List> {
    parse_top(text, 0, false).map(|(list, _)| list)
}

/// Parses the body of the command substitution that starts at `inner` (just past
/// its `$(`).
pub fn parse_substitution(text: &[u8], inner: usize) -> Step<List> {
    parse_top(text, inner, true).map(|(list, _)| list)
}

/// Validates the body after `$(` and moves the cursor past its `)`.
pub fn skip_substitution(text: &[u8], cursor: &mut usize) -> Step<()> {
    let (_, end) = parse_top(text, *cursor, true)?;
    *cursor = end + 1;
    Ok(())
}
