//! JSON (RFC 8259) for SPAM's generated metadata and `--json` output (D-064).
//!
//! Input is hostile: the parser takes bytes, requires UTF-8, limits nesting depth,
//! rejects duplicate object keys and lone surrogates, and reports the line and column
//! (in characters) of the first error. Numbers keep their exact text, always valid
//! RFC 8259 number syntax (`Number` cannot hold anything else); `as_u64` and `as_i64`
//! convert integers without rounding.
//!
//! Output is deterministic: object keys are sorted (they live in a `BTreeMap`), and
//! the same value always gives the same bytes. Signatures cover those written bytes,
//! never a value re-parsed from other text: `1`, `1.0` and `1e0` are different
//! numbers here.

use alloc::collections::BTreeMap;
use alloc::string::String;
use alloc::vec::Vec;
use core::fmt;

/// Nesting deeper than this is an error, so hostile input cannot exhaust the stack.
pub const MAX_DEPTH: usize = 64;

/// A JSON number: its exact text, which is always valid RFC 8259 number syntax.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Number(String);

impl Number {
    /// The number for `text`, if it is valid RFC 8259 number syntax (and nothing else).
    pub fn parse(text: &str) -> Option<Number> {
        let mut parser = Parser { input: text.as_bytes(), pos: 0 };
        match parser.number() {
            Ok(Json::Number(n)) if parser.pos == text.len() => Some(n),
            _ => None,
        }
    }

    pub fn from_u64(value: u64) -> Number {
        Number(alloc::format!("{}", value))
    }

    pub fn from_i64(value: i64) -> Number {
        Number(alloc::format!("{}", value))
    }

    pub fn as_str(&self) -> &str {
        &self.0
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Json {
    Null,
    Bool(bool),
    Number(Number),
    String(String),
    Array(Vec<Json>),
    Object(BTreeMap<String, Json>),
}

impl Json {
    /// A number from an unsigned integer.
    pub fn from_u64(value: u64) -> Json {
        Json::Number(Number::from_u64(value))
    }

    /// A number from a signed integer.
    pub fn from_i64(value: i64) -> Json {
        Json::Number(Number::from_i64(value))
    }

    /// The value as a `u64`, if it is a number without fraction or exponent that fits.
    pub fn as_u64(&self) -> Option<u64> {
        match self {
            Json::Number(n) if is_integer_text(&n.0) => n.0.parse().ok(),
            _ => None,
        }
    }

    /// The value as an `i64`, if it is a number without fraction or exponent that fits.
    pub fn as_i64(&self) -> Option<i64> {
        match self {
            Json::Number(n) if is_integer_text(&n.0) => n.0.parse().ok(),
            _ => None,
        }
    }

    pub fn as_str(&self) -> Option<&str> {
        match self {
            Json::String(text) => Some(text),
            _ => None,
        }
    }

    pub fn as_bool(&self) -> Option<bool> {
        match self {
            Json::Bool(value) => Some(*value),
            _ => None,
        }
    }

    pub fn as_array(&self) -> Option<&[Json]> {
        match self {
            Json::Array(items) => Some(items),
            _ => None,
        }
    }

    pub fn as_object(&self) -> Option<&BTreeMap<String, Json>> {
        match self {
            Json::Object(members) => Some(members),
            _ => None,
        }
    }

    /// The member `key` of an object.
    pub fn get(&self, key: &str) -> Option<&Json> {
        self.as_object().and_then(|members| members.get(key))
    }
}

fn is_integer_text(text: &str) -> bool {
    !text.contains(['.', 'e', 'E'])
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErrorKind {
    NotUtf8,
    UnexpectedEnd,
    UnexpectedByte(u8),
    TrailingData,
    BadNumber,
    BadEscape,
    LoneSurrogate,
    ControlInString,
    DuplicateKey,
    TooDeep,
}

/// A parse error at a line and column (both counted from 1; the column in characters,
/// as in the TOML parser).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub kind: ErrorKind,
    pub line: u32,
    pub column: u32,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "line {}, column {}: ", self.line, self.column)?;
        match self.kind {
            ErrorKind::NotUtf8 => f.write_str("not valid UTF-8"),
            ErrorKind::UnexpectedEnd => f.write_str("unexpected end of input"),
            ErrorKind::UnexpectedByte(b) if b.is_ascii_graphic() => {
                write!(f, "unexpected '{}'", b as char)
            }
            ErrorKind::UnexpectedByte(b) => write!(f, "unexpected byte 0x{:02x}", b),
            ErrorKind::TrailingData => f.write_str("data after the value"),
            ErrorKind::BadNumber => f.write_str("malformed number"),
            ErrorKind::BadEscape => f.write_str("malformed escape sequence"),
            ErrorKind::LoneSurrogate => f.write_str("unpaired UTF-16 surrogate in \\u escape"),
            ErrorKind::ControlInString => f.write_str("control character in a string"),
            ErrorKind::DuplicateKey => f.write_str("duplicate object key"),
            ErrorKind::TooDeep => write!(f, "nested deeper than {} levels", MAX_DEPTH),
        }
    }
}

/// Parses one JSON value; only whitespace may follow it.
pub fn parse(input: &[u8]) -> Result<Json, Error> {
    if core::str::from_utf8(input).is_err() {
        // Report where the first invalid byte is.
        let valid = match core::str::from_utf8(input) {
            Err(e) => e.valid_up_to(),
            Ok(_) => input.len(),
        };
        let mut parser = Parser { input, pos: valid };
        return Err(parser.error(ErrorKind::NotUtf8));
    }
    let mut parser = Parser { input, pos: 0 };
    parser.skip_whitespace();
    let value = parser.value(0)?;
    parser.skip_whitespace();
    if parser.pos != input.len() {
        return Err(parser.error(ErrorKind::TrailingData));
    }
    Ok(value)
}

struct Parser<'a> {
    input: &'a [u8],
    pos: usize,
}

impl Parser<'_> {
    fn error(&mut self, kind: ErrorKind) -> Error {
        let before = &self.input[..self.pos.min(self.input.len())];
        let line = before.iter().filter(|b| **b == b'\n').count() + 1;
        let start = before.iter().rposition(|b| *b == b'\n').map_or(0, |i| i + 1);
        // Every error position is at the start of a character of valid UTF-8 (a NotUtf8
        // error is placed at the end of the valid prefix), so this counts characters.
        let column = core::str::from_utf8(&before[start..]).map_or(before.len() - start, |s| s.chars().count());
        Error {
            kind,
            line: u32::try_from(line).unwrap_or(u32::MAX),
            column: u32::try_from(column + 1).unwrap_or(u32::MAX),
        }
    }

    fn peek(&self) -> Option<u8> {
        self.input.get(self.pos).copied()
    }

    fn unexpected(&mut self) -> Error {
        match self.peek() {
            Some(b) => self.error(ErrorKind::UnexpectedByte(b)),
            None => self.error(ErrorKind::UnexpectedEnd),
        }
    }

    fn skip_whitespace(&mut self) {
        while let Some(b' ' | b'\t' | b'\n' | b'\r') = self.peek() {
            self.pos += 1;
        }
    }

    fn literal(&mut self, word: &[u8], value: Json) -> Result<Json, Error> {
        if self.input[self.pos..].starts_with(word) {
            self.pos += word.len();
            Ok(value)
        } else {
            Err(self.unexpected())
        }
    }

    fn value(&mut self, depth: usize) -> Result<Json, Error> {
        match self.peek() {
            None => Err(self.error(ErrorKind::UnexpectedEnd)),
            Some(b'n') => self.literal(b"null", Json::Null),
            Some(b't') => self.literal(b"true", Json::Bool(true)),
            Some(b'f') => self.literal(b"false", Json::Bool(false)),
            Some(b'"') => self.string().map(Json::String),
            Some(b'[') => self.array(depth + 1),
            Some(b'{') => self.object(depth + 1),
            Some(b'-' | b'0'..=b'9') => self.number(),
            Some(_) => Err(self.unexpected()),
        }
    }

    fn array(&mut self, depth: usize) -> Result<Json, Error> {
        if depth > MAX_DEPTH {
            return Err(self.error(ErrorKind::TooDeep));
        }
        self.pos += 1; // '['
        let mut items = Vec::new();
        self.skip_whitespace();
        if self.peek() == Some(b']') {
            self.pos += 1;
            return Ok(Json::Array(items));
        }
        loop {
            self.skip_whitespace();
            items.push(self.value(depth)?);
            self.skip_whitespace();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b']') => {
                    self.pos += 1;
                    return Ok(Json::Array(items));
                }
                _ => return Err(self.unexpected()),
            }
        }
    }

    fn object(&mut self, depth: usize) -> Result<Json, Error> {
        if depth > MAX_DEPTH {
            return Err(self.error(ErrorKind::TooDeep));
        }
        self.pos += 1; // '{'
        let mut members = BTreeMap::new();
        self.skip_whitespace();
        if self.peek() == Some(b'}') {
            self.pos += 1;
            return Ok(Json::Object(members));
        }
        loop {
            self.skip_whitespace();
            if self.peek() != Some(b'"') {
                return Err(self.unexpected());
            }
            let key_at = self.pos;
            let key = self.string()?;
            self.skip_whitespace();
            if self.peek() != Some(b':') {
                return Err(self.unexpected());
            }
            self.pos += 1;
            self.skip_whitespace();
            let value = self.value(depth)?;
            if members.contains_key(&key) {
                self.pos = key_at;
                return Err(self.error(ErrorKind::DuplicateKey));
            }
            members.insert(key, value);
            self.skip_whitespace();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b'}') => {
                    self.pos += 1;
                    return Ok(Json::Object(members));
                }
                _ => return Err(self.unexpected()),
            }
        }
    }

    fn digits(&mut self) -> usize {
        let start = self.pos;
        while let Some(b'0'..=b'9') = self.peek() {
            self.pos += 1;
        }
        self.pos - start
    }

    /// number = [ minus ] int [ frac ] [ exp ]; int = zero / ( digit1-9 *DIGIT )
    fn number(&mut self) -> Result<Json, Error> {
        let start = self.pos;
        if self.peek() == Some(b'-') {
            self.pos += 1;
        }
        match self.peek() {
            Some(b'0') => {
                self.pos += 1;
                if let Some(b'0'..=b'9') = self.peek() {
                    return Err(self.error(ErrorKind::BadNumber));
                }
            }
            Some(b'1'..=b'9') => {
                self.digits();
            }
            _ => return Err(self.error(ErrorKind::BadNumber)),
        }
        if self.peek() == Some(b'.') {
            self.pos += 1;
            if self.digits() == 0 {
                return Err(self.error(ErrorKind::BadNumber));
            }
        }
        if let Some(b'e' | b'E') = self.peek() {
            self.pos += 1;
            if let Some(b'+' | b'-') = self.peek() {
                self.pos += 1;
            }
            if self.digits() == 0 {
                return Err(self.error(ErrorKind::BadNumber));
            }
        }
        // The bytes are ASCII digits and signs, so this is valid UTF-8.
        let text = core::str::from_utf8(&self.input[start..self.pos]).unwrap_or("");
        Ok(Json::Number(Number(String::from(text))))
    }

    fn hex4(&mut self) -> Result<u32, Error> {
        let mut value = 0u32;
        for _ in 0..4 {
            let digit = match self.peek().and_then(|b| (b as char).to_digit(16)) {
                Some(d) => d,
                None => return Err(self.error(ErrorKind::BadEscape)),
            };
            value = value * 16 + digit;
            self.pos += 1;
        }
        Ok(value)
    }

    fn string(&mut self) -> Result<String, Error> {
        self.pos += 1; // opening quote
        let mut out = String::new();
        loop {
            let run_start = self.pos;
            while let Some(b) = self.peek() {
                if b == b'"' || b == b'\\' || b < 0x20 {
                    break;
                }
                self.pos += 1;
            }
            // The input is valid UTF-8 and the run stops only at ASCII bytes.
            out.push_str(core::str::from_utf8(&self.input[run_start..self.pos]).unwrap_or(""));
            match self.peek() {
                None => return Err(self.error(ErrorKind::UnexpectedEnd)),
                Some(b'"') => {
                    self.pos += 1;
                    return Ok(out);
                }
                Some(b'\\') => {
                    self.pos += 1;
                    let escaped = match self.peek() {
                        Some(b'"') => '"',
                        Some(b'\\') => '\\',
                        Some(b'/') => '/',
                        Some(b'b') => '\u{8}',
                        Some(b'f') => '\u{c}',
                        Some(b'n') => '\n',
                        Some(b'r') => '\r',
                        Some(b't') => '\t',
                        Some(b'u') => {
                            self.pos += 1;
                            let c = self.unicode_escape()?;
                            out.push(c);
                            continue;
                        }
                        _ => return Err(self.error(ErrorKind::BadEscape)),
                    };
                    self.pos += 1;
                    out.push(escaped);
                }
                Some(_) => return Err(self.error(ErrorKind::ControlInString)),
            }
        }
    }

    /// After `\u`: one code point, or a surrogate pair written as two escapes.
    fn unicode_escape(&mut self) -> Result<char, Error> {
        let first = self.hex4()?;
        let code = match first {
            0xd800..=0xdbff => {
                if !self.input[self.pos..].starts_with(b"\\u") {
                    return Err(self.error(ErrorKind::LoneSurrogate));
                }
                self.pos += 2;
                let second = self.hex4()?;
                if !(0xdc00..=0xdfff).contains(&second) {
                    return Err(self.error(ErrorKind::LoneSurrogate));
                }
                0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00)
            }
            0xdc00..=0xdfff => return Err(self.error(ErrorKind::LoneSurrogate)),
            _ => first,
        };
        char::from_u32(code).ok_or_else(|| self.error(ErrorKind::LoneSurrogate))
    }
}

/// Writes `value` as compact JSON (no whitespace).
pub fn to_string(value: &Json) -> String {
    let mut out = String::new();
    write_value(&mut out, value, None, 0);
    out
}

/// `to_string` for output to a terminal or pipe (`--json`): characters
/// `display::unsafe_char` names are written as `\uXXXX` escapes (a surrogate
/// pair above U+FFFF), so the text is valid JSON that decodes to the same
/// strings and no such character reaches a terminal raw (D-114).
pub fn to_string_terminal(value: &Json) -> String {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let plain = to_string(value);
    let mut out = String::with_capacity(plain.len());
    let unit = |out: &mut String, u: u32| {
        out.push_str("\\u");
        for shift in [12, 8, 4, 0] {
            out.push(HEX[((u >> shift) & 15) as usize] as char);
        }
    };
    // Outside strings only ASCII occurs, and every unsafe character inside a
    // string is escaped the same way, so a scan of the whole text is enough.
    for c in plain.chars() {
        if crate::display::unsafe_char(c) {
            let code = c as u32;
            if code > 0xFFFF {
                let v = code - 0x10000;
                unit(&mut out, 0xD800 + (v >> 10));
                unit(&mut out, 0xDC00 + (v & 0x3FF));
            } else {
                unit(&mut out, code);
            }
        } else {
            out.push(c);
        }
    }
    out
}

/// Writes `value` with two-space indentation and a final newline.
pub fn to_string_pretty(value: &Json) -> String {
    let mut out = String::new();
    write_value(&mut out, value, Some(2), 0);
    out.push('\n');
    out
}

fn newline(out: &mut String, indent: Option<usize>, level: usize) {
    if let Some(width) = indent {
        out.push('\n');
        for _ in 0..width * level {
            out.push(' ');
        }
    }
}

fn write_value(out: &mut String, value: &Json, indent: Option<usize>, level: usize) {
    match value {
        Json::Null => out.push_str("null"),
        Json::Bool(true) => out.push_str("true"),
        Json::Bool(false) => out.push_str("false"),
        Json::Number(n) => out.push_str(&n.0),
        Json::String(text) => write_string(out, text),
        Json::Array(items) => {
            out.push('[');
            for (i, item) in items.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                newline(out, indent, level + 1);
                write_value(out, item, indent, level + 1);
            }
            if !items.is_empty() {
                newline(out, indent, level);
            }
            out.push(']');
        }
        Json::Object(members) => {
            out.push('{');
            for (i, (key, item)) in members.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                }
                newline(out, indent, level + 1);
                write_string(out, key);
                out.push(':');
                if indent.is_some() {
                    out.push(' ');
                }
                write_value(out, item, indent, level + 1);
            }
            if !members.is_empty() {
                newline(out, indent, level);
            }
            out.push('}');
        }
    }
}

/// A JSON string: `"` and `\` escaped, control characters as `\n`, `\t` or `\u00XX`,
/// everything else (including non-ASCII) written as UTF-8.
pub fn write_string(out: &mut String, text: &str) {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    out.push('"');
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => {
                let code = c as usize;
                out.push_str("\\u00");
                out.push(HEX[code >> 4] as char);
                out.push(HEX[code & 15] as char);
            }
            c => out.push(c),
        }
    }
    out.push('"');
}
