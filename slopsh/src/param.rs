//! `${NAME}`, `${#NAME}` and the operators of XCU 2.6.2 (D-037):
//!
//! ```text
//!   ${NAME:-word} ${NAME-word}   the value, or word if unset (or null, with ':')
//!   ${NAME:=word} ${NAME=word}   the same, also assigning word to the variable
//!   ${NAME:?word} ${NAME?word}   the value, or an error with word as the message
//!   ${NAME:+word} ${NAME+word}   word if set (and not null, with ':'), else nothing
//!   ${NAME%pat} ${NAME%%pat}     the value without the shortest/longest suffix
//!   ${NAME#pat} ${NAME##pat}     ... prefix matching the pattern
//! ```
//!
//! Only the word that is needed is expanded. Lengths and patterns count bytes (the
//! C locale, D-014).

use alloc::vec::Vec;

use crate::glob::matches;
use crate::say;
use crate::shell::{at, decimal, one_of, OPT_NOUNSET};
use crate::variables::{self, VarError};
use crate::word::{
    append_value, name_char, name_start, positionals, value_of, walk, xp_fail, xp_unset, Expansion, Fail, Walk,
    XP_BRACED, XP_INACTIVE, XP_SQUOTE_LITERAL,
};

#[derive(Clone, Copy, PartialEq, Eq)]
enum Operation {
    Default,
    Assign,
    Error,
    Alternative,
    ShortSuffix,
    LongSuffix,
    ShortPrefix,
    LongPrefix,
}

fn name_end(text: &[u8], name: usize) -> Option<usize> {
    let c = at(text, name);
    let mut end = name;
    if name_start(c) {
        end += 1;
        while name_char(at(text, end)) {
            end += 1;
        }
        return Some(end);
    }
    if c.is_ascii_digit() {
        while at(text, end).is_ascii_digit() {
            end += 1;
        }
        return Some(end);
    }
    if one_of(c, b"?#$!@*-") {
        return Some(end + 1);
    }
    None
}

fn is_pattern(operation: Operation) -> bool {
    matches!(
        operation,
        Operation::ShortSuffix | Operation::LongSuffix | Operation::ShortPrefix | Operation::LongPrefix
    )
}

/// Expands `word` into the current word.
fn expand_word(text: &[u8], xp: &mut Expansion, word: usize, flags: u32) -> Walk {
    xp.other = true;
    let mut cursor = word;
    walk(text, &mut cursor, Some(xp), flags)
}

/// Expands `word` on its own (as [`walk`] reads it with `flags`) and returns a copy;
/// the current word keeps the text only if `keep`.
pub fn expand_apart(text: &[u8], xp: &mut Expansion, word: usize, flags: u32, keep: bool) -> Result<Vec<u8>, Fail> {
    let mark = xp.out.len();
    let pattern_mark = xp.pattern.as_ref().map(|pattern| pattern.len());
    let pattern_remaining = xp.pattern_remaining;
    let fields = xp.fields;
    xp.fields = false; // "$@" joins: one string is needed
    let result = expand_word(text, xp, word, flags);
    xp.fields = fields;
    result?;
    let copy = xp.out[mark..].to_vec();
    if !keep {
        *xp.space += xp.out.len() - mark;
        xp.out.truncate(mark);
        if let (Some(pattern), Some(length)) = (xp.pattern.as_mut(), pattern_mark) {
            pattern.truncate(length);
        }
        xp.pattern_remaining = pattern_remaining;
    }
    Ok(copy)
}

/// The pattern of %, %%, # and ##: written pattern characters act, quoted and
/// expanded ones are literal, also inside double quotes (XCU 2.6.2).
fn expand_pattern(text: &[u8], xp: &mut Expansion, word: usize) -> Result<Vec<u8>, Fail> {
    let remaining = *xp.space;
    let mut inner = Expansion::new(&mut *xp.shell, &mut *xp.space);
    inner.pattern = Some(Vec::new());
    inner.pattern_remaining = remaining.saturating_mul(2);
    let mut cursor = word;
    let result = walk(text, &mut cursor, Some(&mut inner), XP_BRACED);
    *inner.space += inner.out.len();
    let (reported, errno) = (inner.reported, inner.errno);
    let pattern = inner.pattern.take().unwrap_or_default();
    drop(inner);
    if let Err(error) = result {
        xp.reported = reported;
        xp.errno = errno;
        return Err(error);
    }
    Ok(pattern)
}

/// The part of `value` left after removing the matching prefix or suffix:
/// (start, length).
fn remove_match(value: &[u8], pattern: &[u8], operation: Operation) -> (usize, usize) {
    let total = value.len();
    for step in 0..=total {
        if operation == Operation::ShortPrefix || operation == Operation::LongPrefix {
            let i = if operation == Operation::ShortPrefix { step } else { total - step };
            if matches(pattern, &value[..i]) {
                return (i, total - i);
            }
        } else {
            let i = if operation == Operation::ShortSuffix { total - step } else { step };
            if matches(pattern, &value[i..]) {
                return (0, i);
            }
        }
    }
    (0, total)
}

fn report(xp: &mut Expansion, name: &[u8], message: &[u8]) -> Walk {
    say!(name, b": ", message);
    xp_fail(xp)
}

fn evaluate(text: &[u8], xp: &mut Expansion, name: &[u8], colon: bool, operation: Operation, word: usize, flags: u32) -> Walk {
    let (value, set) = value_of(xp.shell, name);
    let use_word = !set || (colon && value.is_empty());
    match operation {
        Operation::Default if use_word => expand_word(text, xp, word, flags),
        Operation::Default => xp.append_text(&value),
        Operation::Alternative if use_word => {
            xp.other = true;
            Ok(())
        }
        Operation::Alternative => expand_word(text, xp, word, flags),
        Operation::Error if use_word => {
            let message = expand_apart(text, xp, word, flags, false)?;
            if message.is_empty() {
                report(xp, name, b"parameter null or not set")
            } else {
                report(xp, name, &message)
            }
        }
        Operation::Assign if use_word => {
            if !name_start(name[0]) {
                return report(xp, name, b"cannot assign in this way");
            }
            let assigned = expand_apart(text, xp, word, flags, true)?;
            match variables::set(xp.shell, name, &assigned, false) {
                Ok(()) => Ok(()),
                Err(VarError::Readonly) => xp_fail(xp),
                Err(VarError::Errno(error)) => {
                    xp.errno = error;
                    Err(Fail::Expansion)
                }
            }
        }
        Operation::Error | Operation::Assign => xp.append_text(&value),
        _ if !set && xp.shell.option(OPT_NOUNSET) => xp_unset(xp, name),
        _ if !set => {
            xp.other = true;
            Ok(())
        }
        _ => {
            let pattern = expand_pattern(text, xp, word)?;
            let (start, length) = remove_match(&value, &pattern, operation);
            xp.append_text(&value[start..start + length])
        }
    }
}

fn append_length(xp: &mut Expansion, name: &[u8]) -> Walk {
    let number = if name[0] == b'@' || name[0] == b'*' {
        decimal(xp.shell.positionals.len() as i64)
    } else {
        let (value, set) = value_of(xp.shell, name);
        if !set && xp.shell.option(OPT_NOUNSET) {
            return xp_unset(xp, name);
        }
        decimal(value.len() as i64)
    };
    xp.append_text(&number)
}

/// `${...}`; `cursor` is at the '$'.
pub fn braced(text: &[u8], cursor: &mut usize, xp: Option<&mut Expansion>, quoted: bool) -> Walk {
    let dollar = *cursor;
    let mut name = dollar + 2;
    let mut length = false;

    if at(text, name) == b'#' && at(text, name + 1) != b'}' {
        // ${#NAME}; ${#} is $#
        if let Some(after) = name_end(text, name + 1) {
            if at(text, after) == b'}' {
                length = true;
                name += 1;
            }
        }
    }
    let Some(end) = name_end(text, name) else {
        let ended = at(text, name) == 0;
        let message = if ended { "expected '}' to end ${" } else { "unsupported parameter" };
        return Err(crate::word::syntax(dollar, message, ended).into());
    };
    let name_bytes = &text[name..end];

    if length || at(text, end) == b'}' {
        if at(text, end) != b'}' {
            return Err(crate::word::syntax(end, "expected '}' after parameter", false).into());
        }
        *cursor = end + 1;
        let Some(xp) = xp else {
            return Ok(());
        };
        if length {
            return append_length(xp, name_bytes);
        }
        if name_bytes[0] == b'@' || name_bytes[0] == b'*' {
            return positionals(xp, name_bytes[0] == b'@' || !quoted);
        }
        xp.other = true;
        return append_value(xp, name_bytes);
    }

    let colon = at(text, end) == b':';
    let op = end + usize::from(colon);
    let operation = match at(text, op) {
        b'-' => Operation::Default,
        b'=' => Operation::Assign,
        b'?' => Operation::Error,
        b'+' => Operation::Alternative,
        b'%' if !colon => {
            if at(text, op + 1) == b'%' {
                Operation::LongSuffix
            } else {
                Operation::ShortSuffix
            }
        }
        b'#' if !colon => {
            if at(text, op + 1) == b'#' {
                Operation::LongPrefix
            } else {
                Operation::ShortPrefix
            }
        }
        _ => return Err(crate::word::syntax(end, "expected '}' after parameter", false).into()),
    };
    let long = operation == Operation::LongSuffix || operation == Operation::LongPrefix;
    let word = op + 1 + usize::from(long);

    // Inside double quotes the word is quoted too, and ' is an ordinary character,
    // except in a pattern, whose quoting is its own.
    let mut flags = XP_BRACED;
    if quoted && !is_pattern(operation) {
        flags |= XP_INACTIVE | XP_SQUOTE_LITERAL;
    }
    let mut word_end = word;
    walk(text, &mut word_end, None, flags)?;
    *cursor = word_end + 1;
    let Some(xp) = xp else {
        return Ok(());
    };
    evaluate(text, xp, name_bytes, colon, operation, word, flags)
}
