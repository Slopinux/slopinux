//! Arithmetic expansion `$((expression))` (XCU 2.6.4, D-038). The text is first
//! expanded as if in double quotes, then evaluated as a C-like expression on signed
//! 64-bit integers:
//!
//! ```text
//!   ( )   unary + - ~ !   * / %   + -   << >>   < <= > >=   == !=   &   ^   |
//!   &&   ||   ?:   = *= /= %= += -= <<= >>= &= ^= |=
//! ```
//!
//! Overflow, division by zero and shift counts outside 0..63 are errors. A variable
//! named without `$` must hold an integer (empty or unset is 0). ++, -- and the
//! comma operator are not supported. The branch of &&, || or ?: that is not taken is
//! parsed but not evaluated.

use alloc::vec::Vec;

use sloplibc::errno::Errno;

use crate::shell::{at, decimal, OPT_NOUNSET};
use crate::variables::{self, VarError};
use crate::word::{name_char, name_start, syntax, value_of, walk, xp_fail, Expansion, Walk, XP_ARITH, XP_INACTIVE, XP_SQUOTE_LITERAL};
use crate::{err_raw, param};

const ARITH_DEPTH_MAX: u32 = 200;

/// Operators, longest first so "<<=" is not read as "<<" or "<".
const OPERATORS: [&[u8]; 37] = [
    b"<<=", b">>=", b"&&", b"||", b"<<", b">>", b"<=", b">=", b"==", b"!=", b"+=", b"-=", b"*=", b"/=",
    b"%=", b"&=", b"^=", b"|=", b"++", b"--", b"+", b"-", b"*", b"/", b"%", b"<", b">", b"&", b"|", b"^",
    b"!", b"~", b"?", b":", b"=", b"(", b")",
];

/// Why the evaluation failed.
#[derive(Clone, Copy)]
enum Problem {
    Message(&'static str),
    Errno(Errno),
    /// Reported already.
    Reported,
}

/// The marker for a failed step; the problem is in `Arith::error`.
struct Failed;

type Step<T> = Result<T, Failed>;

struct Arith<'x, 'a> {
    xp: &'x mut Expansion<'a>,
    text: &'x [u8],
    p: usize,
    depth: u32,
    /// The first problem.
    error: Option<Problem>,
    /// A variable named in the message.
    subject: Vec<u8>,
}

fn digit_value(c: u8, base: u64) -> Option<u64> {
    let value = match c {
        b'0'..=b'9' => u64::from(c - b'0'),
        b'a'..=b'f' => u64::from(c - b'a') + 10,
        b'A'..=b'F' => u64::from(c - b'A') + 10,
        _ => return None,
    };
    if value < base {
        Some(value)
    } else {
        None
    }
}

/// An integer constant (decimal, 0 octal or 0x hexadecimal) whose magnitude is at
/// most `limit`.
fn magnitude(text: &[u8], cursor: &mut usize, limit: u64) -> Option<u64> {
    let mut p = *cursor;
    let mut base = 10;
    if at(text, p) == b'0' && (at(text, p + 1) == b'x' || at(text, p + 1) == b'X') {
        base = 16;
        p += 2;
    } else if at(text, p) == b'0' {
        base = 8;
    }
    let digits = p;
    let mut total: u64 = 0;
    while let Some(digit) = digit_value(at(text, p), base) {
        if total > limit / base {
            return None;
        }
        total = total * base + digit;
        if total > limit {
            return None;
        }
        p += 1;
    }
    if p == digits || name_char(at(text, p)) {
        return None;
    }
    *cursor = p;
    Some(total)
}

fn blank(c: u8) -> bool {
    c == b' ' || c == b'\t' || c == b'\n'
}

impl Arith<'_, '_> {
    fn fail<T>(&mut self, problem: Problem) -> Step<T> {
        if self.error.is_none() {
            self.error = Some(problem);
        }
        Err(Failed)
    }

    fn message<T>(&mut self, message: &'static str) -> Step<T> {
        self.fail(Problem::Message(message))
    }

    fn blanks(&mut self) {
        while blank(at(self.text, self.p)) {
            self.p += 1;
        }
    }

    /// The operator at the cursor.
    fn peek(&mut self) -> Option<&'static [u8]> {
        self.blanks();
        OPERATORS.iter().copied().find(|op| self.text.get(self.p..).is_some_and(|rest| rest.starts_with(op)))
    }

    fn accept(&mut self, op: &[u8]) -> bool {
        if self.peek() != Some(op) {
            return false;
        }
        self.p += op.len();
        true
    }

    fn set_subject(&mut self, name: &[u8]) {
        self.subject = name[..name.len().min(63)].to_vec();
    }

    /// A variable's value as an integer, optionally signed; empty or unset is 0.
    fn variable(&mut self, name: &[u8]) -> Step<i64> {
        let (text, set) = value_of(self.xp.shell, name);
        if !set && self.xp.shell.option(OPT_NOUNSET) {
            self.set_subject(name);
            return self.message("parameter not set");
        }
        if !set {
            return Ok(0);
        }
        let mut p = 0;
        while blank(at(&text, p)) {
            p += 1;
        }
        let negative = at(&text, p) == b'-';
        if at(&text, p) == b'-' || at(&text, p) == b'+' {
            p += 1;
        }
        if at(&text, p) == 0 && p == 0 {
            return Ok(0);
        }
        // With a minus sign the magnitude may be i64::MAX + 1: i64::MIN, which
        // $((...)) itself produces (PR #35 review).
        let limit = i64::MAX as u64 + u64::from(negative);
        let total = magnitude(&text, &mut p, limit);
        while blank(at(&text, p)) {
            p += 1;
        }
        match total {
            Some(total) if at(&text, p) == 0 => Ok(if !negative {
                total as i64
            } else if total > i64::MAX as u64 {
                i64::MIN
            } else {
                -(total as i64)
            }),
            _ => {
                self.set_subject(name);
                self.message("not a number")
            }
        }
    }

    fn primary(&mut self, skip: bool) -> Step<i64> {
        self.blanks();
        if self.accept(b"(") {
            self.depth += 1;
            if self.depth > ARITH_DEPTH_MAX {
                return self.message("expression nested too deeply");
            }
            let value = self.assignment(skip)?;
            self.depth -= 1;
            return if self.accept(b")") { Ok(value) } else { self.message("expected ')'") };
        }
        let c = at(self.text, self.p);
        if c.is_ascii_digit() {
            let mut p = self.p;
            return match magnitude(self.text, &mut p, i64::MAX as u64) {
                Some(value) => {
                    self.p = p;
                    Ok(value as i64)
                }
                None => self.message("invalid number"),
            };
        }
        if name_start(c) {
            let name = self.p;
            while name_char(at(self.text, self.p)) {
                self.p += 1;
            }
            if skip {
                return Ok(0);
            }
            let text = self.text;
            return self.variable(&text[name..self.p]);
        }
        self.message(if c == 0 { "expression ends early" } else { "expected a number or a name" })
    }

    fn unary(&mut self, skip: bool) -> Step<i64> {
        let op = self.peek();
        if op == Some(b"++") || op == Some(b"--") {
            return self.message("++ and -- are not supported");
        }
        let op = match op {
            Some(op @ (b"+" | b"-" | b"~" | b"!")) => op[0],
            _ => return self.primary(skip),
        };
        self.p += 1;
        if op == b'-' {
            // -9223372036854775808, as $((x)) prints i64::MIN and $(($x)) reads it
            // back: the constant itself is one past i64::MAX (PR #35 review).
            self.blanks();
            let start = self.p;
            let limit = i64::MAX as u64 + 1;
            let mut p = self.p;
            if at(self.text, p).is_ascii_digit() && magnitude(self.text, &mut p, limit) == Some(limit) {
                self.p = p;
                return Ok(if skip { 0 } else { i64::MIN });
            }
            self.p = start;
        }
        self.depth += 1;
        if self.depth > ARITH_DEPTH_MAX {
            return self.message("expression nested too deeply");
        }
        let value = self.unary(skip)?;
        self.depth -= 1;
        if skip {
            return Ok(value);
        }
        match op {
            b'-' => match value.checked_neg() {
                Some(negated) => Ok(negated),
                None => self.message("overflow"),
            },
            b'~' => Ok(!value),
            b'!' => Ok(i64::from(value == 0)),
            _ => Ok(value),
        }
    }

    /// `left op right` for the binary and compound-assignment operators.
    fn apply(&mut self, op: &[u8], left: i64, right: i64) -> Step<i64> {
        let overflow = |a: &mut Self| a.message("overflow");
        match op {
            b"*" => left.checked_mul(right).map_or_else(|| overflow(self), Ok),
            b"/" | b"%" => {
                if right == 0 {
                    return self.message("division by zero");
                }
                if left == i64::MIN && right == -1 {
                    return if op == b"/" { self.message("overflow") } else { Ok(0) };
                }
                Ok(if op == b"/" { left / right } else { left % right })
            }
            b"+" => left.checked_add(right).map_or_else(|| overflow(self), Ok),
            b"-" => left.checked_sub(right).map_or_else(|| overflow(self), Ok),
            b"<<" | b">>" => {
                if !(0..=63).contains(&right) {
                    return self.message("shift count out of range");
                }
                if op == b">>" {
                    return Ok(left >> right); // arithmetic: the sign is kept
                }
                let result = ((left as u64) << right) as i64;
                if result >> right != left {
                    return self.message("overflow");
                }
                Ok(result)
            }
            b"<" => Ok(i64::from(left < right)),
            b"<=" => Ok(i64::from(left <= right)),
            b">" => Ok(i64::from(left > right)),
            b">=" => Ok(i64::from(left >= right)),
            b"==" => Ok(i64::from(left == right)),
            b"!=" => Ok(i64::from(left != right)),
            b"&" => Ok(left & right),
            b"^" => Ok(left ^ right),
            b"|" => Ok(left | right),
            _ => self.message("unknown operator"),
        }
    }

    fn binary(&mut self, skip: bool, minimum: u32) -> Step<i64> {
        let mut value = self.unary(skip)?;
        loop {
            let op = self.peek();
            let level = precedence(op);
            if level == 0 || level < minimum {
                return Ok(value);
            }
            let Some(op) = op else {
                return Ok(value);
            };
            self.p += op.len();
            if op == b"&&" || op == b"||" {
                let and = op == b"&&";
                let decided = if and { value == 0 } else { value != 0 };
                let right = self.binary(skip || decided, level + 1)?;
                if !skip {
                    value = if decided { i64::from(!and) } else { i64::from(right != 0) };
                }
                continue;
            }
            let right = self.binary(skip, level + 1)?;
            if !skip {
                value = self.apply(op, value, right)?;
            }
        }
    }

    fn conditional(&mut self, skip: bool) -> Step<i64> {
        let value = self.binary(skip, 1)?;
        if !self.accept(b"?") {
            return Ok(value);
        }
        self.depth += 1;
        if self.depth > ARITH_DEPTH_MAX {
            return self.message("expression nested too deeply");
        }
        let then_value = self.assignment(skip || value == 0)?;
        if !self.accept(b":") {
            return self.message("expected ':'");
        }
        let else_value = self.conditional(skip || value != 0)?;
        self.depth -= 1;
        Ok(if value != 0 { then_value } else { else_value })
    }

    fn assignment(&mut self, skip: bool) -> Step<i64> {
        self.blanks();
        let start = self.p;
        if name_start(at(self.text, self.p)) {
            while name_char(at(self.text, self.p)) {
                self.p += 1;
            }
            let text = self.text;
            let name = &text[start..self.p];
            let op = self.peek();
            if let Some(op) = op {
                let assigning = op.last() == Some(&b'=') && !matches!(op, b"==" | b"!=" | b"<=" | b">=");
                if assigning {
                    self.p += op.len();
                    self.depth += 1;
                    if self.depth > ARITH_DEPTH_MAX {
                        return self.message("expression nested too deeply");
                    }
                    let mut value = self.assignment(skip)?;
                    self.depth -= 1;
                    if skip {
                        return Ok(value);
                    }
                    if op.len() > 1 {
                        // x op= y is x = x op y
                        let current = self.variable(name)?;
                        value = self.apply(&op[..op.len() - 1], current, value)?;
                    }
                    if name.len() >= 256 {
                        return self.message("variable name too long");
                    }
                    return match variables::set(self.xp.shell, name, &decimal(value), false) {
                        Ok(()) => Ok(value),
                        Err(VarError::Readonly) => self.fail(Problem::Reported),
                        Err(VarError::Errno(error)) => self.fail(Problem::Errno(error)),
                    };
                }
            }
            self.p = start;
        }
        self.conditional(skip)
    }
}

fn precedence(op: Option<&[u8]>) -> u32 {
    match op {
        Some(b"*" | b"/" | b"%") => 10,
        Some(b"+" | b"-") => 9,
        Some(b"<<" | b">>") => 8,
        Some(b"<" | b"<=" | b">" | b">=") => 7,
        Some(b"==" | b"!=") => 6,
        Some(b"&") => 5,
        Some(b"^") => 4,
        Some(b"|") => 3,
        Some(b"&&") => 2,
        Some(b"||") => 1,
        _ => 0,
    }
}

/// Evaluates `text` (already expanded); reports an error.
fn evaluate(xp: &mut Expansion, text: &[u8]) -> Result<i64, ()> {
    let mut a = Arith { xp, text, p: 0, depth: 0, error: None, subject: Vec::new() };
    a.blanks();
    if at(text, a.p) == 0 {
        return Ok(0); // $(( )) is 0
    }
    if let Ok(value) = a.assignment(false) {
        a.blanks();
        if at(text, a.p) == 0 {
            return Ok(value);
        }
        let op = a.peek();
        let message = if op == Some(b"++") || op == Some(b"--") {
            "++ and -- are not supported"
        } else if at(text, a.p) == b')' {
            "unbalanced ')'"
        } else {
            "unexpected text after the expression"
        };
        let _ = a.message::<()>(message);
    }
    let problem = a.error.unwrap_or(Problem::Errno(Errno::ENOMEM));
    let subject = core::mem::take(&mut a.subject);
    let detail: &dyn crate::diag::Part = match &problem {
        Problem::Message(message) => message,
        Problem::Errno(error) => error,
        Problem::Reported => &"",
    };
    if !matches!(problem, Problem::Reported) {
        if subject.is_empty() {
            err_raw!(b"slopsh: $((", text, b")): ", detail, b"\n");
        } else {
            err_raw!(b"slopsh: $((", text, b")): ", subject, b": ", detail, b"\n");
        }
    }
    let _ = xp_fail(a.xp);
    Err(())
}

/// `$((...))`; `cursor` is at the '$'.
pub fn arithmetic(text: &[u8], cursor: &mut usize, xp: Option<&mut Expansion>) -> Walk {
    let inner = *cursor + 3;
    let mut end = inner;
    let flags = XP_ARITH | XP_INACTIVE | XP_SQUOTE_LITERAL;
    walk(text, &mut end, None, flags)?;
    if at(text, end + 1) != b')' {
        return Err(syntax(end, "expected '))' to end $((", at(text, end + 1) == 0).into());
    }
    *cursor = end + 2;
    let Some(xp) = xp else {
        return Ok(());
    };
    let expression = param::expand_apart(text, xp, inner, flags, false)?;
    let Ok(value) = evaluate(xp, &expression) else {
        return Err(crate::word::Fail::Expansion);
    };
    xp.other = true;
    xp.append(&decimal(value), false)
}
