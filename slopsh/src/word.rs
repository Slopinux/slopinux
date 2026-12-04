//! Words: one scanner both validates a word while parsing (no [`Expansion`]) and
//! expands it when the command runs.
//!
//! When the word may be globbed, a parallel pattern is built in which every quoted,
//! escaped or expanded byte that is special to [`crate::glob::matches`] is preceded
//! by a backslash, so only pattern characters written unquoted in the script act.
//!
//! The bytes of one simple command's expanded words are bounded by
//! `ARGUMENT_BYTES`, counted with a terminating NUL each as `execve` will see them
//! (the "space"). The text being expanded never contains NUL, so NUL serves as the
//! boundary between the fields `"$@"` produces.

use alloc::vec::Vec;

use sloplibc::errno::Errno;
use sloplibc::global::Global;

use crate::ast::{Redirect, Word};
use crate::shell::{at, decimal, one_of, Shell, ARGUMENT_BYTES, OPT_NOGLOB, OPT_NOUNSET, PARSE_DEPTH_MAX};
use crate::{glob, options, param, say, subst, tilde, variables};

/// How [`walk`] reads its text.
/// The word of `${NAME OP word}`: ends at '}'.
pub const XP_BRACED: u32 = 1;
/// Inside double quotes: nothing is a pattern.
pub const XP_INACTIVE: u32 = 2;
/// ... and ' is an ordinary character.
pub const XP_SQUOTE_LITERAL: u32 = 4;
/// Tilde expansion also after '=' and ':'.
pub const XP_ASSIGNMENT: u32 = 8;
/// The text of `$((...))`: ends at an unmatched ')'.
pub const XP_ARITH: u32 = 16;

/// `at` is an offset into the text being parsed. An incomplete error can be
/// resolved by reading more input (open quote, compound command or here-document,
/// trailing `|`, `&&`, `||` or `\`, open `$(`).
#[derive(Clone, Copy, Debug)]
pub struct SyntaxError {
    pub message: &'static str,
    pub at: usize,
    pub incomplete: bool,
}

pub fn syntax(at: usize, message: &'static str, incomplete: bool) -> SyntaxError {
    SyntaxError { message, at, incomplete }
}

/// Why a walk stopped.
pub enum Fail {
    Syntax(SyntaxError),
    /// An expansion error: reported already if the expansion says so, otherwise
    /// its `errno` explains it.
    Expansion,
}

impl From<SyntaxError> for Fail {
    fn from(error: SyntaxError) -> Fail {
        Fail::Syntax(error)
    }
}

pub type Walk = Result<(), Fail>;

/// The state of expanding one word.
pub struct Expansion<'a> {
    pub shell: &'a mut Shell,
    /// Bytes the command's words may still take.
    pub space: &'a mut usize,
    /// The word so far.
    pub out: Vec<u8>,
    /// `None` when the word is not globbed.
    pub pattern: Option<Vec<u8>>,
    pub pattern_remaining: usize,
    /// An unquoted '*', '?' or '[' was seen.
    pub glob: bool,
    /// A diagnostic was already printed.
    pub reported: bool,
    /// `"$@"` may split the word into several fields.
    pub fields: bool,
    /// Field boundaries written so far.
    pub breaks: usize,
    /// `"$@"` or unquoted `$*` was expanded ...
    pub saw_list: bool,
    /// ... with at least one parameter.
    pub listed: bool,
    /// Anything else contributed to the word.
    pub other: bool,
    /// The cause of an unreported failure.
    pub errno: Errno,
}

impl<'a> Expansion<'a> {
    pub fn new(shell: &'a mut Shell, space: &'a mut usize) -> Expansion<'a> {
        Expansion {
            shell,
            space,
            out: Vec::new(),
            pattern: None,
            pattern_remaining: 0,
            glob: false,
            reported: false,
            fields: false,
            breaks: 0,
            saw_list: false,
            listed: false,
            other: false,
            errno: Errno::EINVAL,
        }
    }

    /// Adds `text` to the word; `active` bytes keep their meaning in a pattern.
    pub fn append(&mut self, text: &[u8], active: bool) -> Walk {
        if text.len() > *self.space {
            self.errno = Errno::E2BIG;
            return Err(Fail::Expansion);
        }
        self.out.extend_from_slice(text);
        *self.space -= text.len();
        self.pattern_add(text.len(), active)
    }

    /// Adds the last `count` bytes of the word to the pattern.
    pub fn pattern_add(&mut self, count: usize, active: bool) -> Walk {
        let Some(pattern) = self.pattern.as_mut() else {
            return Ok(());
        };
        let text = &self.out[self.out.len() - count..];
        for &c in text {
            let special = one_of(c, b"*?[]!-:\\");
            let need = if special && !active { 2 } else { 1 };
            if active && (c == b'*' || c == b'?' || c == b'[') {
                self.glob = true;
            }
            if need > self.pattern_remaining {
                self.errno = Errno::E2BIG;
                return Err(Fail::Expansion);
            }
            if need == 2 {
                pattern.push(b'\\');
            }
            pattern.push(c);
            self.pattern_remaining -= need;
        }
        Ok(())
    }

    /// Adds `text` to the word as quoted text.
    pub fn append_text(&mut self, text: &[u8]) -> Walk {
        self.other = true;
        self.append(text, false)
    }
}

/// Appends through an optional expansion (nothing happens while validating).
fn append(xp: &mut Option<&mut Expansion>, text: &[u8], active: bool) -> Walk {
    match xp {
        Some(xp) => xp.append(text, active),
        None => Ok(()),
    }
}

pub fn name_start(c: u8) -> bool {
    c.is_ascii_alphabetic() || c == b'_'
}

pub fn name_char(c: u8) -> bool {
    name_start(c) || c.is_ascii_digit()
}

pub fn valid_name(name: &[u8]) -> bool {
    match name.split_first() {
        Some((&first, rest)) => name_start(first) && rest.iter().all(|&c| name_char(c)),
        None => false,
    }
}

pub fn word_end(c: u8) -> bool {
    c == 0 || one_of(c, b" \t\n;|&<>()")
}

/// An expansion error: the shell exits unless it is interactive (XCU 2.8.1).
pub fn xp_fail(xp: &mut Expansion) -> Walk {
    xp.reported = true;
    if !xp.shell.interactive {
        xp.shell.exiting = true;
    }
    Err(Fail::Expansion)
}

/// `set -u`: expanding an unset parameter is an expansion error.
pub fn xp_unset(xp: &mut Expansion, name: &[u8]) -> Walk {
    say!(name, b": parameter not set");
    xp_fail(xp)
}

/// The value of a parameter (special, positional or a variable), or `None` if
/// it is unset.
pub fn parameter_value(shell: &Shell, name: &[u8]) -> Option<Vec<u8>> {
    match name.first().copied().unwrap_or(0) {
        b'?' => Some(decimal(i64::from(shell.status))),
        b'#' => Some(decimal(shell.positionals.len() as i64)),
        b'$' => Some(decimal(i64::from(shell.pid))),
        b'-' => Some(options::dash(shell)),
        b'!' => {
            // Unset until a background job starts.
            if shell.last_background == 0 {
                None
            } else {
                Some(decimal(i64::from(shell.last_background)))
            }
        }
        c if c.is_ascii_digit() => {
            let mut position: usize = 0;
            for &digit in name {
                position = position.checked_mul(10)?.checked_add(usize::from(digit - b'0'))?;
            }
            if position == 0 {
                Some(shell.name.clone())
            } else {
                shell.positionals.get(position - 1).cloned()
            }
        }
        _ => variables::get(shell, name),
    }
}

/// As [`parameter_value`], but `$@` and `$*` give the positional parameters joined
/// with spaces, and count as set only when there is at least one. The flag is
/// whether the parameter is set.
pub fn value_of(shell: &Shell, name: &[u8]) -> (Vec<u8>, bool) {
    if name.first() == Some(&b'@') || name.first() == Some(&b'*') {
        return (shell.positionals.join(&b' '), !shell.positionals.is_empty());
    }
    match parameter_value(shell, name) {
        Some(value) => (value, true),
        None => (Vec::new(), false),
    }
}

/// `$NAME` into the current word (a `set -u` error if unset).
pub fn append_value(xp: &mut Expansion, name: &[u8]) -> Walk {
    match parameter_value(xp.shell, name) {
        Some(value) => xp.append(&value, false),
        None if xp.shell.option(OPT_NOUNSET) => xp_unset(xp, name),
        None => Ok(()),
    }
}

/// `$@` and `$*` (POSIX XCU 2.5.2). With `separate` (`$@`, or `$*` unquoted, since
/// Slopsh never splits fields), each positional parameter becomes its own field
/// where fields are being produced; otherwise (quoted `$*`, or a context that needs
/// one string, such as an assignment) they are joined with spaces. Slopsh has no
/// IFS: the separator is always a space.
pub fn positionals(xp: &mut Expansion, separate: bool) -> Walk {
    let split = separate && xp.fields;
    if separate {
        xp.saw_list = true;
        if !xp.shell.positionals.is_empty() {
            xp.listed = true;
        }
    } else {
        xp.other = true;
    }
    for i in 0..xp.shell.positionals.len() {
        if i > 0 {
            xp.append(if split { b"\0" } else { b" " }, false)?;
            if split {
                xp.breaks += 1;
            }
        }
        let value = xp.shell.positionals[i].clone();
        xp.append(&value, false)?;
    }
    Ok(())
}

/// `$(...)`: `cursor` is just past `$(`.
fn substitution(text: &[u8], cursor: &mut usize, xp: Option<&mut Expansion>) -> Walk {
    let inner = *cursor;
    crate::parse::skip_substitution(text, cursor)?;
    let Some(xp) = xp else {
        return Ok(());
    };
    xp.other = true;
    let start = xp.out.len();
    if subst::substitute(xp, inner).is_err() {
        xp.reported = true;
        return Err(Fail::Expansion);
    }
    let added = xp.out.len() - start;
    xp.pattern_add(added, false)
}

/// One budget for nested `${...}` and `$((...))`, checked while parsing, so their
/// recursion cannot exhaust the stack (PR #34 review).
static NESTING: Global<usize> = Global::new(0);

/// A `$` expansion; `cursor` is at the '$'.
pub fn parameter(text: &[u8], cursor: &mut usize, mut xp: Option<&mut Expansion>, quoted: bool) -> Walk {
    let braced = at(text, *cursor + 1) == b'{';
    if braced || (at(text, *cursor + 1) == b'(' && at(text, *cursor + 2) == b'(') {
        if NESTING.with(|n| *n) == PARSE_DEPTH_MAX {
            return Err(syntax(*cursor, "expansions nested too deeply", false).into());
        }
        NESTING.with(|n| *n += 1);
        let result = if braced {
            param::braced(text, cursor, xp, quoted)
        } else {
            crate::arith::arithmetic(text, cursor, xp)
        };
        NESTING.with(|n| *n -= 1);
        return result;
    }
    let dollar = *cursor;
    *cursor += 1;
    let name = *cursor;
    let mut end = name;
    let first = at(text, name);
    if first == b'(' {
        *cursor += 1;
        return substitution(text, cursor, xp);
    }
    if name_start(first) {
        end += 1;
        while name_char(at(text, end)) {
            end += 1;
        }
    } else if first.is_ascii_digit() || one_of(first, b"?#$!@*-") {
        end += 1;
    } else {
        return append(&mut xp, &text[dollar..dollar + 1], false);
    }
    *cursor = end;
    let Some(xp) = xp else {
        return Ok(());
    };
    if first == b'@' || first == b'*' {
        return positionals(xp, first == b'@' || !quoted);
    }
    xp.other = true;
    append_value(xp, &text[name..end])
}

/// Tilde expansion starts a word, a brace word, and in an assignment the value
/// (after the first '=' only) and each part after an unquoted ':' (XCU 2.6.1).
fn tilde_point(flags: u32, at_start: bool, at_value: bool, seen_equals: bool, previous: u8) -> bool {
    if at_start {
        return flags & XP_ASSIGNMENT == 0;
    }
    flags & XP_ASSIGNMENT != 0 && seen_equals && (at_value || previous == b':')
}

/// Scans (and with an expansion, expands) one word from `cursor`, which ends past
/// it.
pub fn walk(text: &[u8], cursor: &mut usize, mut xp: Option<&mut Expansion>, flags: u32) -> Walk {
    let mut quote = 0u8;
    let mut start = *cursor;
    let mut quote_start = *cursor;
    let mut list_before_quote = false;
    let braced = flags & XP_BRACED != 0;
    let arith = flags & XP_ARITH != 0;
    let mut depth: usize = 0; // open '(' in $((...))
    let inactive = flags & XP_INACTIVE != 0;
    let mut seen_equals = false;
    let mut value: Option<usize> = None; // an assignment's value starts here
    let mut previous = 0u8;

    loop {
        let c = at(text, *cursor);
        if c == 0 {
            break;
        }
        let more = quote != 0
            || if braced {
                c != b'}'
            } else if arith {
                c != b')' || depth > 0
            } else {
                !word_end(c)
            };
        if !more {
            break;
        }
        let mut literal = *cursor;
        *cursor += 1;
        if arith && quote == 0 {
            if c == b'(' {
                depth += 1;
            } else if c == b')' {
                depth -= 1;
            }
        }
        let mut active = quote == 0 && !inactive;
        let before = previous;
        previous = if quote == 0 { c } else { 0 };

        if c == b'~' && quote == 0 && !inactive {
            if let Some(x) = xp.as_deref_mut() {
                if tilde_point(flags, literal == start, value == Some(literal), seen_equals, before) {
                    *cursor = literal;
                    if tilde::expand(text, cursor, x, flags)? {
                        continue;
                    }
                    *cursor = literal + 1;
                }
            }
        }
        if c == b'=' && quote == 0 && !seen_equals {
            seen_equals = true;
            value = Some(*cursor);
        }

        if c == quote {
            // "" without "$@" inside is an empty field of its own, like ''.
            if quote == b'"' {
                if let Some(x) = xp.as_deref_mut() {
                    if x.saw_list == list_before_quote {
                        x.other = true;
                    }
                }
            }
            quote = 0;
            continue;
        }
        if quote == 0 && (c == b'"' || (c == b'\'' && flags & XP_SQUOTE_LITERAL == 0)) {
            quote = c;
            quote_start = literal;
            if let Some(x) = xp.as_deref_mut() {
                list_before_quote = x.saw_list;
                if c == b'\'' {
                    x.other = true; // '' is an empty field of its own
                }
            }
            continue;
        }
        if quote != b'\'' && c == b'`' {
            return Err(syntax(literal, "backquote substitution is not supported; use $(...)", false).into());
        }
        if quote != b'\'' && c == b'$' {
            *cursor = literal;
            parameter(text, cursor, xp.as_deref_mut(), quote == b'"' || inactive)?;
            continue;
        }
        if quote != b'\'' && c == b'\\' {
            let next = at(text, *cursor);
            if next == 0 {
                return Err(syntax(literal, "unfinished escape", true).into());
            }
            if next == b'\n' {
                // A line continuation.
                *cursor += 1;
                // Removed text: a tilde-prefix may still start after it, as it could
                // before it (PR #34 review).
                previous = before;
                if value == Some(literal) {
                    value = Some(*cursor);
                }
                if literal == start {
                    start = *cursor;
                }
                continue;
            }
            // In double quotes, \ escapes only $ ` " \ (and } in a brace word).
            if (quote == 0 && !inactive) || one_of(next, b"$`\"\\") || (braced && next == b'}') {
                literal = *cursor;
                *cursor += 1;
                active = false;
            }
        }
        if let Some(x) = xp.as_deref_mut() {
            x.other = true;
            x.append(&text[literal..literal + 1], active)?;
        }
    }
    if quote != 0 {
        return Err(syntax(quote_start, "unclosed quote", true).into());
    }
    if braced && at(text, *cursor) != b'}' {
        return Err(syntax(*cursor, "expected '}' to end ${", true).into());
    }
    if arith && at(text, *cursor) != b')' {
        return Err(syntax(*cursor, "expected '))' to end $((", true).into());
    }
    Ok(())
}

/// Scans one word for the parser.
pub fn scan_word(text: &[u8], cursor: &mut usize) -> Result<Word, SyntaxError> {
    let start = *cursor;
    if word_end(at(text, start)) {
        return Err(syntax(start, "unsupported operator", false));
    }
    match walk(text, cursor, None, 0) {
        Ok(()) => {}
        Err(Fail::Syntax(error)) => return Err(error),
        Err(Fail::Expansion) => return Err(syntax(start, "unsupported operator", false)),
    }
    let mut name_end = start;
    if name_start(at(text, name_end)) {
        name_end += 1;
        while name_char(at(text, name_end)) {
            name_end += 1;
        }
    }
    let name_len = if at(text, name_end) == b'=' { name_end - start } else { 0 };
    Ok(Word { start, len: *cursor - start, name_len })
}

/// Expands a word with its terminating NUL; reports a failure here, so the
/// caller only sees it happened.
fn expand_as(text: &[u8], word: &Word, xp: &mut Expansion, flags: u32) -> Result<(), ()> {
    let mut cursor = word.start;
    let result = walk(text, &mut cursor, Some(xp), flags).and_then(|()| xp.append(b"\0", false));
    match result {
        Ok(()) => Ok(()),
        Err(_) => {
            if !xp.reported {
                say!(b"word expansion: ", xp.errno);
            }
            Err(())
        }
    }
}

/// The word as one string (redirection operands, the `case` subject). Its bytes stay
/// counted in `space`.
pub fn expand(shell: &mut Shell, space: &mut usize, text: &[u8], word: &Word) -> Option<Vec<u8>> {
    let mut xp = Expansion::new(shell, space);
    expand_as(text, word, &mut xp, 0).ok()?;
    xp.out.pop();
    Some(xp.out)
}

/// NAME=VALUE: tilde expansion also after '=' and each ':' of the value.
pub fn expand_assignment(shell: &mut Shell, space: &mut usize, text: &[u8], word: &Word) -> Option<Vec<u8>> {
    let mut xp = Expansion::new(shell, space);
    expand_as(text, word, &mut xp, XP_ASSIGNMENT).ok()?;
    xp.out.pop();
    Some(xp.out)
}

fn too_many_arguments() -> Result<(), ()> {
    say!(b"word expansion: too many arguments");
    Err(())
}

/// The fields of a command word, added to `argv` (at most `capacity` in all).
pub fn expand_fields(
    shell: &mut Shell,
    space: &mut usize,
    text: &[u8],
    word: &Word,
    argv: &mut Vec<Vec<u8>>,
    capacity: usize,
) -> Result<(), ()> {
    let noglob = shell.option(OPT_NOGLOB);
    let mut xp = Expansion::new(shell, space);
    xp.pattern = Some(Vec::new());
    xp.pattern_remaining = 2 * ARGUMENT_BYTES;
    xp.fields = true;
    expand_as(text, word, &mut xp, 0)?;
    let consumed = xp.out.len();
    // A word that is nothing but "$@" gives no field when there are no parameters.
    // Count parameters, not text: an empty first parameter also starts with NUL.
    if xp.saw_list && !xp.other && !xp.listed {
        *xp.space += consumed;
        return Ok(());
    }
    xp.out.pop();
    // Several fields from "$@": each is one argument; they are not globbed.
    if xp.breaks > 0 {
        for field in xp.out.split(|&byte| byte == 0) {
            if argv.len() == capacity {
                return too_many_arguments();
            }
            argv.push(field.to_vec());
        }
        return Ok(());
    }
    if xp.glob && !noglob {
        let saved = *xp.space;
        *xp.space = saved + consumed;
        let mut pattern = xp.pattern.take().unwrap_or_default();
        pattern.pop();
        let matches = glob::glob(&pattern, xp.space, argv, capacity)?;
        if matches != 0 {
            return Ok(());
        }
        *xp.space = saved; // no match: the word stays as written
    }
    if argv.len() == capacity {
        return too_many_arguments();
    }
    argv.push(xp.out);
    Ok(())
}

/// Case patterns: unquoted pattern characters act, everything else is literal.
pub fn expand_pattern(shell: &mut Shell, space: &mut usize, text: &[u8], word: &Word) -> Option<Vec<u8>> {
    let mut xp = Expansion::new(shell, space);
    xp.pattern = Some(Vec::new());
    xp.pattern_remaining = 2 * ARGUMENT_BYTES;
    expand_as(text, word, &mut xp, 0).ok()?;
    let mut pattern = xp.pattern.take().unwrap_or_default();
    // Reuse the space taken by the plain expansion for the pattern.
    *xp.space += xp.out.len();
    if pattern.len() > *xp.space {
        say!(b"word expansion: ", Errno::E2BIG);
        return None;
    }
    *xp.space -= pattern.len();
    pattern.pop();
    Some(pattern)
}

/// A here-document body with an unquoted delimiter: `$` expansions and command
/// substitution apply, and a backslash escapes only `$`, backquote, backslash and
/// newline. Quotes are ordinary characters. With `<<-`, leading tabs are removed
/// from each line.
fn walk_heredoc(
    text: &[u8],
    start: usize,
    length: usize,
    literal: bool,
    strip_tabs: bool,
    mut xp: Option<&mut Expansion>,
) -> Walk {
    let end = start + length;
    let mut cursor = start;
    let mut line_start = true;
    while cursor < end {
        let mut byte = cursor;
        cursor += 1;
        let c = text[byte];
        if line_start && strip_tabs && c == b'\t' {
            continue;
        }
        line_start = c == b'\n';
        if !literal && c == b'`' {
            return Err(syntax(byte, "backquote substitution is not supported; use $(...)", false).into());
        }
        if !literal && c == b'$' {
            cursor = byte;
            parameter(text, &mut cursor, xp.as_deref_mut(), true)?;
            if cursor > end {
                return Err(syntax(byte, "expansion runs past the end of the here-document", false).into());
            }
            continue;
        }
        if !literal && c == b'\\' && cursor < end {
            if text[cursor] == b'\n' {
                cursor += 1;
                line_start = true;
                continue;
            }
            if one_of(text[cursor], b"$`\\") {
                byte = cursor;
                cursor += 1;
            }
        }
        append(&mut xp, &text[byte..byte + 1], false)?;
    }
    Ok(())
}

/// Checks the expansions of a here-document body while parsing, as words are.
pub fn check_heredoc(text: &[u8], start: usize, length: usize) -> Option<SyntaxError> {
    match walk_heredoc(text, start, length, false, false, None) {
        Err(Fail::Syntax(error)) => Some(error),
        _ => None,
    }
}

/// The body of a here-document, expanded unless its delimiter was quoted.
pub fn expand_heredoc(shell: &mut Shell, space: &mut usize, text: &[u8], redirect: &Redirect) -> Option<Vec<u8>> {
    let body = redirect.body.as_ref().map(|body| body.get()).unwrap_or_default();
    let mut xp = Expansion::new(shell, space);
    let result = walk_heredoc(text, body.start, body.len, redirect.body_literal, redirect.strip_tabs, Some(&mut xp));
    match result {
        Ok(()) => Some(xp.out),
        Err(Fail::Syntax(error)) => {
            say!(b"here-document: ", error.message);
            None
        }
        Err(Fail::Expansion) => {
            if !xp.reported {
                say!(b"here-document: ", xp.errno);
            }
            None
        }
    }
}
