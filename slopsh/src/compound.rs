//! Compound commands (POSIX XCU 2.9.4) and function definitions (2.9.5):
//!
//! ```text
//!   { list }   ( list )   if list then list [elif list then list]... [else list] fi
//!   while list do list done   until list do list done
//!   for NAME [in word...] do list done
//!   case word in [(]pattern[|pattern]...) list ;; ... esac
//!   NAME ( ) compound-command
//! ```

use alloc::rc::Rc;
use alloc::vec;
use alloc::vec::Vec;

use sloplibc::global::Global;

use crate::ast::{CaseItem, Command, Connector, Kind, List, Pipeline, Word};
use crate::parse::{fail, gap, keyword, Parser, Step};
use crate::shell::{at, PARSE_DEPTH_MAX, WORDS_MAX};
use crate::word::{name_char, name_start, scan_word, word_end};

/// Compound commands being parsed, one inside the other.
static DEPTH: Global<usize> = Global::new(0);

fn expected(keyword: &[u8]) -> &'static str {
    match keyword {
        b"}" => "expected '}'",
        b")" => "expected ')'",
        b"then" => "expected 'then'",
        b"fi" => "expected 'fi'",
        b"do" => "expected 'do'",
        b"done" => "expected 'done'",
        b"in" => "expected 'in'",
        b"esac" => "expected 'esac'",
        _ => "syntax error",
    }
}

impl Parser<'_> {
    /// Input ending where more is required is incomplete: the caller may read on.
    fn missing<T>(&self, cursor: usize, message: &'static str) -> Step<T> {
        fail(cursor, message, at(self.text, cursor) == 0)
    }

    fn expect(&self, cursor: usize, word: &[u8]) -> Step<usize> {
        let end = if word == b")" {
            if at(self.text, cursor) == b')' {
                Some(cursor + 1)
            } else {
                None
            }
        } else {
            keyword(self.text, cursor, word)
        };
        match end {
            Some(end) => Ok(gap(self.text, end)),
            None => self.missing(cursor, expected(word)),
        }
    }

    /// A list that must contain at least one command.
    fn body(&mut self, cursor: usize) -> Step<(usize, List)> {
        let (cursor, list) = self.list(cursor)?;
        if list.is_empty() {
            return self.missing(cursor, "expected command");
        }
        Ok((cursor, list))
    }

    /// `if`; an elif becomes an `if` nested as the else branch. The chain is read in
    /// a loop: it is not bounded by the nesting limit.
    fn parse_if(&mut self, cursor: usize) -> Step<(usize, Kind)> {
        let text = self.text;
        // (condition, body) of each branch.
        let mut branches: Vec<(List, List)> = Vec::new();
        let mut cursor = cursor;
        let else_body = loop {
            let (next, condition) = self.body(cursor)?;
            let next = self.expect(next, b"then")?;
            let (next, body) = self.body(next)?;
            branches.push((condition, body));
            if let Some(after) = keyword(text, next, b"elif") {
                cursor = after;
                continue;
            }
            let mut next = next;
            let mut else_body = Vec::new();
            if let Some(after) = keyword(text, next, b"else") {
                let (after, list) = self.body(after)?;
                next = after;
                else_body = list;
            }
            cursor = self.expect(next, b"fi")?;
            break else_body;
        };
        let mut else_body = else_body;
        while branches.len() > 1 {
            let Some((condition, body)) = branches.pop() else {
                break;
            };
            let nested = Command { kind: Kind::If { condition, body, else_body }, redirects: Vec::new() };
            else_body = vec![Pipeline {
                commands: vec![nested],
                connector: Connector::Then,
                negated: false,
                background: false,
                text: 0,
                text_end: 0,
            }];
        }
        let Some((condition, body)) = branches.pop() else {
            return fail(cursor, "syntax error", false);
        };
        Ok((cursor, Kind::If { condition, body, else_body }))
    }

    fn parse_loop(&mut self, cursor: usize, until: bool) -> Step<(usize, Kind)> {
        let (cursor, condition) = self.body(cursor)?;
        let (cursor, body) = self.loop_body(cursor)?;
        Ok((cursor, Kind::Loop { until, condition, body }))
    }

    /// `do list done`.
    fn loop_body(&mut self, cursor: usize) -> Step<(usize, List)> {
        let cursor = self.expect(cursor, b"do")?;
        let (cursor, body) = self.body(cursor)?;
        let cursor = self.expect(cursor, b"done")?;
        Ok((cursor, body))
    }

    fn parse_for(&mut self, cursor: usize) -> Step<(usize, Kind)> {
        const MESSAGE: &str = "expected a variable name after 'for'";
        let text = self.text;
        let mut cursor = gap(text, cursor);
        if at(text, cursor) == 0 {
            return self.missing(cursor, MESSAGE);
        }
        if word_end(at(text, cursor)) {
            return fail(cursor, MESSAGE, false);
        }
        let name = match scan_word(text, &mut cursor) {
            Ok(name) if name.name_len == 0 => name,
            _ => return fail(cursor, MESSAGE, false),
        };
        for (i, &c) in text[name.start..name.start + name.len].iter().enumerate() {
            if if i == 0 { !name_start(c) } else { !name_char(c) } {
                return fail(name.start, "invalid variable name after 'for'", false);
            }
        }
        let mut words: Vec<Word> = Vec::new();
        let mut has_in = false;
        cursor = self.linebreaks(cursor)?;
        if let Some(after) = keyword(text, cursor, b"in") {
            has_in = true;
            cursor = gap(text, after);
            while !crate::parse::command_end(at(text, cursor)) {
                if words.len() + 1 == WORDS_MAX {
                    return fail(cursor, "too many words and redirections", false);
                }
                words.push(scan_word(text, &mut cursor)?);
                cursor = gap(text, cursor);
            }
            if at(text, cursor) != b';' && at(text, cursor) != b'\n' {
                return self.missing(cursor, "expected ';' or newline before 'do'");
            }
        }
        if at(text, cursor) == b';' && at(text, cursor + 1) != b';' {
            cursor += 1;
        }
        cursor = self.linebreaks(cursor)?;
        let (cursor, body) = self.loop_body(cursor)?;
        Ok((cursor, Kind::For { name, has_in, words, body }))
    }

    /// `( pattern | ... )`.
    fn patterns(&mut self, cursor: usize) -> Step<(usize, Vec<Word>)> {
        const MESSAGE: &str = "expected a case pattern";
        let text = self.text;
        let mut cursor = cursor;
        let mut patterns = Vec::new();
        if at(text, cursor) == b'(' {
            cursor = gap(text, cursor + 1);
        }
        loop {
            if patterns.len() == WORDS_MAX {
                return fail(cursor, "too many words and redirections", false);
            }
            if at(text, cursor) == 0 {
                return self.missing(cursor, MESSAGE);
            }
            if word_end(at(text, cursor)) {
                return fail(cursor, MESSAGE, false);
            }
            patterns.push(scan_word(text, &mut cursor)?);
            cursor = gap(text, cursor);
            if at(text, cursor) != b'|' {
                break;
            }
            cursor = gap(text, cursor + 1);
        }
        let cursor = self.expect(cursor, b")")?;
        Ok((cursor, patterns))
    }

    fn parse_case(&mut self, cursor: usize) -> Step<(usize, Kind)> {
        const MESSAGE: &str = "expected a word after 'case'";
        let text = self.text;
        let mut cursor = gap(text, cursor);
        if at(text, cursor) == 0 {
            return self.missing(cursor, MESSAGE);
        }
        if word_end(at(text, cursor)) {
            return fail(cursor, MESSAGE, false);
        }
        let subject = match scan_word(text, &mut cursor) {
            Ok(subject) => subject,
            Err(_) => return fail(cursor, MESSAGE, false),
        };
        cursor = self.linebreaks(cursor)?;
        cursor = self.expect(cursor, b"in")?;
        let mut items = Vec::new();
        loop {
            cursor = self.linebreaks(cursor)?;
            if let Some(end) = keyword(text, cursor, b"esac") {
                return Ok((gap(text, end), Kind::Case { subject, items }));
            }
            if at(text, cursor) == 0 {
                return self.missing(cursor, "expected 'esac'");
            }
            let (next, patterns) = self.patterns(cursor)?;
            let (next, body) = self.list(next)?;
            items.push(CaseItem { patterns, body });
            cursor = next;
            if at(text, cursor) == b';' && at(text, cursor + 1) == b';' {
                cursor += 2;
                continue;
            }
            if let Some(end) = keyword(text, cursor, b"esac") {
                return Ok((gap(text, end), Kind::Case { subject, items }));
            }
            return self.missing(cursor, "expected ';;' or 'esac'");
        }
    }

    fn parse_group(&mut self, cursor: usize, subshell: bool) -> Step<(usize, Kind)> {
        let (cursor, body) = self.body(cursor)?;
        let cursor = self.expect(cursor, if subshell { b")" } else { b"}" })?;
        Ok((cursor, if subshell { Kind::Subshell(body) } else { Kind::Group(body) }))
    }

    /// The compound command at `cursor` with its redirections, or `None` (and
    /// `cursor`) when none starts here.
    pub fn compound(&mut self, cursor: usize) -> Step<(usize, Option<Command>)> {
        let text = self.text;
        if !matches!(at(text, cursor), b'(' | b'{' | b'i' | b'w' | b'u' | b'f' | b'c') {
            return Ok((cursor, None));
        }
        if DEPTH.with(|depth| *depth) == PARSE_DEPTH_MAX {
            return fail(cursor, "compound commands nested too deeply", false);
        }
        DEPTH.with(|depth| *depth += 1);
        let parsed = if at(text, cursor) == b'(' {
            Some(self.parse_group(cursor + 1, true))
        } else if let Some(next) = keyword(text, cursor, b"{") {
            Some(self.parse_group(next, false))
        } else if let Some(next) = keyword(text, cursor, b"if") {
            Some(self.parse_if(next))
        } else if let Some(next) = keyword(text, cursor, b"while") {
            Some(self.parse_loop(next, false))
        } else if let Some(next) = keyword(text, cursor, b"until") {
            Some(self.parse_loop(next, true))
        } else if let Some(next) = keyword(text, cursor, b"for") {
            Some(self.parse_for(next))
        } else {
            keyword(text, cursor, b"case").map(|next| self.parse_case(next))
        };
        DEPTH.with(|depth| *depth -= 1);
        let Some(parsed) = parsed else {
            return Ok((cursor, None)); // a simple command starting with i, w, ...
        };
        let (next, kind) = parsed?;
        let mut command = Command { kind, redirects: Vec::new() };
        let next = self.redirects(next, &mut command.redirects)?;
        Ok((next, Some(command)))
    }

    /// `NAME ( ) compound-command`; `cursor` is at the '('.
    pub fn function(&mut self, cursor: usize, name: Word) -> Step<(usize, Command)> {
        let text = self.text;
        let cursor = gap(text, cursor + 1);
        if at(text, cursor) != b')' {
            return self.missing(cursor, "expected ')' in function definition");
        }
        let cursor = self.linebreaks(cursor + 1)?;
        if at(text, cursor) == 0 {
            return self.missing(cursor, "expected a function body");
        }
        let (cursor, body) = self.compound(cursor)?;
        let Some(body) = body else {
            return fail(cursor, "a function body must be a compound command", false);
        };
        Ok((cursor, Command { kind: Kind::Function { name, body: Rc::new(body) }, redirects: Vec::new() }))
    }
}
