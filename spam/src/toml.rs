//! A documented subset of TOML 1.0 for the files people write: `package.toml`,
//! recipes and configuration (D-064; the subset is specified in docs/spam/README.md).
//!
//! Supported: comments, `key = value` with bare, quoted and dotted keys, `[table]`,
//! `[[array.of.tables]]`, basic and literal strings (single line), decimal integers
//! (64-bit, `_` between digits), booleans, arrays (over several lines, trailing comma)
//! and inline tables (simple keys). Floats, dates and times, multi-line strings and
//! hexadecimal, octal or binary integers are reported as unsupported, never guessed.
//!
//! Input is hostile: bytes must be UTF-8, nesting is limited, every redefinition is an
//! error, and the first error is reported with its line and column.

use alloc::collections::BTreeMap;
use alloc::string::String;
use alloc::vec::Vec;
use core::fmt;

/// Arrays and inline tables nested deeper than this are an error, and so are keys and
/// table headers with more parts.
pub const MAX_DEPTH: usize = 32;

pub type Table = BTreeMap<String, Value>;

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Value {
    String(String),
    Integer(i64),
    Boolean(bool),
    Array(Vec<Value>),
    Table(Table),
}

impl Value {
    pub fn as_str(&self) -> Option<&str> {
        match self {
            Value::String(s) => Some(s),
            _ => None,
        }
    }

    pub fn as_integer(&self) -> Option<i64> {
        match self {
            Value::Integer(i) => Some(*i),
            _ => None,
        }
    }

    pub fn as_bool(&self) -> Option<bool> {
        match self {
            Value::Boolean(b) => Some(*b),
            _ => None,
        }
    }

    pub fn as_array(&self) -> Option<&[Value]> {
        match self {
            Value::Array(items) => Some(items),
            _ => None,
        }
    }

    pub fn as_table(&self) -> Option<&Table> {
        match self {
            Value::Table(t) => Some(t),
            _ => None,
        }
    }

    /// The entry `key` of a table.
    pub fn get(&self, key: &str) -> Option<&Value> {
        self.as_table().and_then(|t| t.get(key))
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErrorKind {
    NotUtf8,
    UnexpectedEnd,
    Unexpected(char),
    ExpectedNewline,
    BareCarriageReturn,
    ControlCharacter,
    BadEscape,
    BadInteger,
    IntegerOverflow,
    /// A TOML feature outside the subset, named.
    Unsupported(&'static str),
    DuplicateKey,
    TableRedefined,
    /// A key or header goes through something that is not a table.
    NotATable,
    TooDeep,
}

/// A parse error at a line and column (both counted from 1; the column in characters).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub kind: ErrorKind,
    pub line: u32,
    pub column: u32,
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "line {}, column {}: {}", self.line, self.column, self.kind)
    }
}

impl fmt::Display for ErrorKind {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match *self {
            ErrorKind::NotUtf8 => f.write_str("not valid UTF-8"),
            ErrorKind::UnexpectedEnd => f.write_str("unexpected end of input"),
            ErrorKind::Unexpected(c) if c.is_control() => {
                write!(f, "unexpected character U+{:04X}", c as u32)
            }
            ErrorKind::Unexpected(c) => write!(f, "unexpected '{}'", c),
            ErrorKind::ExpectedNewline => f.write_str("expected the end of the line"),
            ErrorKind::BareCarriageReturn => f.write_str("carriage return without line feed"),
            ErrorKind::ControlCharacter => f.write_str("control character"),
            ErrorKind::BadEscape => f.write_str("malformed escape sequence"),
            ErrorKind::BadInteger => f.write_str("malformed integer"),
            ErrorKind::IntegerOverflow => f.write_str("integer does not fit in 64 bits"),
            ErrorKind::Unsupported(what) => write!(f, "{} is not supported", what),
            ErrorKind::DuplicateKey => f.write_str("key defined twice"),
            ErrorKind::TableRedefined => f.write_str("table defined twice"),
            ErrorKind::NotATable => f.write_str("key path goes through a value that is not a table"),
            ErrorKind::TooDeep => write!(f, "nested deeper than {} levels", MAX_DEPTH),
        }
    }
}

/// Parses a whole document into its root table.
pub fn parse(input: &[u8]) -> Result<Table, Error> {
    parse_into(input, None)
}

/// Where each statement of a document is: the full key path a `key = value` line
/// defines (the current table's path plus the key) or a `[header]` names, and its
/// line (from 1), in document order. Used to name the line of a value that parses
/// but a caller refuses (configuration files, D-132).
pub type Located = Vec<(Vec<String>, u32)>;

/// [`parse`], also returning where each statement is.
pub fn parse_located(input: &[u8]) -> Result<(Table, Located), Error> {
    let mut located = Vec::new();
    let table = parse_into(input, Some(&mut located))?;
    Ok((table, located))
}

fn parse_into(input: &[u8], located: Option<&mut Located>) -> Result<Table, Error> {
    let text = match core::str::from_utf8(input) {
        Ok(text) => text,
        Err(e) => {
            let mut parser = Parser::new("");
            // Position the error at the first bad byte, counted over the valid prefix.
            let prefix = core::str::from_utf8(&input[..e.valid_up_to()]).unwrap_or("");
            parser.text = prefix;
            parser.pos = prefix.len();
            return Err(parser.error(ErrorKind::NotUtf8));
        }
    };
    let mut parser = Parser::new(text);
    parser.document(located)
}

// ------------------------------------------------------------------ table building

#[derive(Clone, Copy, PartialEq, Eq)]
enum Kind {
    /// Created on the way to a deeper `[header]`; a later `[header]` may define it.
    Implicit,
    /// Defined by its own `[header]` or `[[header]]`.
    Explicit,
    /// Created by a dotted key.
    Dotted,
}

struct TableNode {
    kind: Kind,
    entries: BTreeMap<String, Node>,
}

enum Node {
    /// A finished value: scalars, arrays and inline tables, which cannot be extended.
    Value(Value),
    Table(TableNode),
    ArrayOfTables(Vec<TableNode>),
}

impl TableNode {
    fn new(kind: Kind) -> TableNode {
        TableNode { kind, entries: BTreeMap::new() }
    }

    fn into_table(self) -> Table {
        let mut table = Table::new();
        for (key, node) in self.entries {
            let value = match node {
                Node::Value(v) => v,
                Node::Table(t) => Value::Table(t.into_table()),
                Node::ArrayOfTables(list) => {
                    Value::Array(list.into_iter().map(|t| Value::Table(t.into_table())).collect())
                }
            };
            table.insert(key, value);
        }
        table
    }
}

/// The table at `path` below `table`, through the last element of any array of tables,
/// creating missing tables as implicit ones.
fn descend<'t>(mut table: &'t mut TableNode, path: &[String]) -> Result<&'t mut TableNode, ErrorKind> {
    for part in path {
        let node = table
            .entries
            .entry(part.clone())
            .or_insert_with(|| Node::Table(TableNode::new(Kind::Implicit)));
        table = match node {
            Node::Table(t) => t,
            Node::ArrayOfTables(list) => match list.last_mut() {
                Some(t) => t,
                None => return Err(ErrorKind::NotATable),
            },
            Node::Value(_) => return Err(ErrorKind::NotATable),
        };
    }
    Ok(table)
}

// ------------------------------------------------------------------------ parser

struct Parser<'a> {
    text: &'a str,
    pos: usize,
}

fn is_bare_key_char(c: char) -> bool {
    c.is_ascii_alphanumeric() || c == '_' || c == '-'
}

impl<'a> Parser<'a> {
    fn new(text: &'a str) -> Parser<'a> {
        Parser { text, pos: 0 }
    }

    fn error(&self, kind: ErrorKind) -> Error {
        let before = &self.text[..self.pos.min(self.text.len())];
        let line = before.matches('\n').count() + 1;
        let start = before.rfind('\n').map_or(0, |i| i + 1);
        let column = before[start..].chars().count() + 1;
        Error {
            kind,
            line: u32::try_from(line).unwrap_or(u32::MAX),
            column: u32::try_from(column).unwrap_or(u32::MAX),
        }
    }

    fn peek(&self) -> Option<char> {
        self.text[self.pos..].chars().next()
    }

    fn peek_at(&self, offset: usize) -> Option<char> {
        self.text[self.pos..].chars().nth(offset)
    }

    fn bump(&mut self) {
        if let Some(c) = self.peek() {
            self.pos += c.len_utf8();
        }
    }

    fn starts_with(&self, s: &str) -> bool {
        self.text[self.pos..].starts_with(s)
    }

    fn unexpected(&self) -> Error {
        match self.peek() {
            None => self.error(ErrorKind::UnexpectedEnd),
            Some('\r') => self.error(ErrorKind::BareCarriageReturn),
            Some(c) => self.error(ErrorKind::Unexpected(c)),
        }
    }

    fn expect(&mut self, c: char) -> Result<(), Error> {
        if self.peek() == Some(c) {
            self.bump();
            Ok(())
        } else {
            Err(self.unexpected())
        }
    }

    fn skip_spaces(&mut self) {
        while let Some(' ' | '\t') = self.peek() {
            self.bump();
        }
    }

    /// A comment up to (not including) the end of the line.
    fn skip_comment(&mut self) -> Result<(), Error> {
        if self.peek() != Some('#') {
            return Ok(());
        }
        while let Some(c) = self.peek() {
            if c == '\n' || c == '\r' {
                break;
            }
            if c.is_control() && c != '\t' {
                return Err(self.error(ErrorKind::ControlCharacter));
            }
            self.bump();
        }
        Ok(())
    }

    /// A line ending (LF or CRLF); true if one was consumed.
    fn newline(&mut self) -> Result<bool, Error> {
        match self.peek() {
            Some('\n') => {
                self.bump();
                Ok(true)
            }
            Some('\r') => {
                if self.peek_at(1) == Some('\n') {
                    self.pos += 2;
                    Ok(true)
                } else {
                    Err(self.error(ErrorKind::BareCarriageReturn))
                }
            }
            _ => Ok(false),
        }
    }

    /// Spaces, comments and line endings, as allowed between array elements.
    fn skip_blank(&mut self) -> Result<(), Error> {
        loop {
            self.skip_spaces();
            self.skip_comment()?;
            if !self.newline()? {
                return Ok(());
            }
        }
    }

    /// After an item: optional spaces and comment, then a line end or the input's end.
    fn end_of_line(&mut self) -> Result<(), Error> {
        self.skip_spaces();
        self.skip_comment()?;
        if self.peek().is_none() || self.newline()? {
            Ok(())
        } else {
            Err(self.error(ErrorKind::ExpectedNewline))
        }
    }

    fn document(&mut self, mut located: Option<&mut Located>) -> Result<Table, Error> {
        let mut root = TableNode::new(Kind::Explicit);
        let mut current: Vec<String> = Vec::new();
        // The line of the last recorded statement, counted onwards from there
        // (statements only move forward; rescanning from the start for each one
        // made a file of thousands of statements quadratic).
        let mut counted = (0usize, 1u32);
        loop {
            self.skip_spaces();
            match self.peek() {
                None => break,
                Some('#') => {
                    self.skip_comment()?;
                    self.end_of_line()?;
                }
                Some('\n' | '\r') => {
                    self.newline()?;
                }
                Some('[') => {
                    let at = self.pos;
                    current = self.header(&mut root)?;
                    if let Some(list) = located.as_deref_mut() {
                        list.push((current.clone(), self.line_from(&mut counted, at)));
                    }
                    self.end_of_line()?;
                }
                Some(_) => {
                    let at = self.pos;
                    let (key, value) = self.key_value(0)?;
                    if let Some(list) = located.as_deref_mut() {
                        let mut path = current.clone();
                        path.extend(key.iter().cloned());
                        list.push((path, self.line_from(&mut counted, at)));
                    }
                    let table = descend(&mut root, &current).map_err(|k| self.error_at(at, k))?;
                    insert_dotted(table, key, value).map_err(|k| self.error_at(at, k))?;
                    self.end_of_line()?;
                }
            }
        }
        Ok(root.into_table())
    }

    /// The line (from 1) of the byte position `at`, given `counted`: an earlier
    /// position and its line, which becomes `at` and its line.
    fn line_from(&self, counted: &mut (usize, u32), at: usize) -> u32 {
        let (from, line) = *counted;
        let line = match self.text.get(from..at) {
            Some(between) => {
                let breaks = between.bytes().filter(|b| *b == b'\n').count();
                line.saturating_add(u32::try_from(breaks).unwrap_or(u32::MAX))
            }
            None => self.error_at(at, ErrorKind::UnexpectedEnd).line,
        };
        *counted = (at, line);
        line
    }

    fn error_at(&self, at: usize, kind: ErrorKind) -> Error {
        Parser { text: self.text, pos: at }.error(kind)
    }

    /// `[a.b]` or `[[a.b]]`; returns the path of the table that follows.
    fn header(&mut self, root: &mut TableNode) -> Result<Vec<String>, Error> {
        let at = self.pos;
        let array = self.starts_with("[[");
        self.pos += if array { 2 } else { 1 };
        self.skip_spaces();
        let path = self.key()?;
        self.skip_spaces();
        if array {
            if !self.starts_with("]]") {
                return Err(self.unexpected());
            }
            self.pos += 2;
        } else {
            self.expect(']')?;
        }
        let (last, parents) = match path.split_last() {
            Some(split) => split,
            None => return Err(self.error_at(at, ErrorKind::Unexpected('['))),
        };
        let parent = descend(root, parents).map_err(|k| self.error_at(at, k))?;
        let result = match (array, parent.entries.get_mut(last)) {
            (false, None) => {
                parent.entries.insert(last.clone(), Node::Table(TableNode::new(Kind::Explicit)));
                Ok(())
            }
            (false, Some(Node::Table(t))) if t.kind == Kind::Implicit => {
                t.kind = Kind::Explicit;
                Ok(())
            }
            (false, Some(_)) => Err(ErrorKind::TableRedefined),
            (true, None) => {
                let list = alloc::vec![TableNode::new(Kind::Explicit)];
                parent.entries.insert(last.clone(), Node::ArrayOfTables(list));
                Ok(())
            }
            (true, Some(Node::ArrayOfTables(list))) => {
                list.push(TableNode::new(Kind::Explicit));
                Ok(())
            }
            (true, Some(_)) => Err(ErrorKind::TableRedefined),
        };
        result.map_err(|k| self.error_at(at, k))?;
        Ok(path)
    }

    /// A key: simple keys separated by dots (spaces allowed around the dots).
    fn key(&mut self) -> Result<Vec<String>, Error> {
        let mut parts = Vec::new();
        loop {
            if parts.len() == MAX_DEPTH {
                return Err(self.error(ErrorKind::TooDeep));
            }
            parts.push(self.simple_key()?);
            self.skip_spaces();
            if self.peek() != Some('.') {
                return Ok(parts);
            }
            self.bump();
            self.skip_spaces();
        }
    }

    fn simple_key(&mut self) -> Result<String, Error> {
        match self.peek() {
            Some('"') => {
                if self.starts_with("\"\"\"") {
                    return Err(self.error(ErrorKind::Unsupported("a multi-line string")));
                }
                self.basic_string()
            }
            Some('\'') => {
                if self.starts_with("'''") {
                    return Err(self.error(ErrorKind::Unsupported("a multi-line string")));
                }
                self.literal_string()
            }
            Some(c) if is_bare_key_char(c) => {
                let start = self.pos;
                while let Some(c) = self.peek() {
                    if !is_bare_key_char(c) {
                        break;
                    }
                    self.bump();
                }
                Ok(String::from(&self.text[start..self.pos]))
            }
            _ => Err(self.unexpected()),
        }
    }

    fn key_value(&mut self, depth: usize) -> Result<(Vec<String>, Value), Error> {
        let key = self.key()?;
        self.skip_spaces();
        self.expect('=')?;
        self.skip_spaces();
        let value = self.value(depth)?;
        Ok((key, value))
    }

    fn value(&mut self, depth: usize) -> Result<Value, Error> {
        match self.peek() {
            None => Err(self.error(ErrorKind::UnexpectedEnd)),
            Some('"') => {
                if self.starts_with("\"\"\"") {
                    return Err(self.error(ErrorKind::Unsupported("a multi-line string")));
                }
                self.basic_string().map(Value::String)
            }
            Some('\'') => {
                if self.starts_with("'''") {
                    return Err(self.error(ErrorKind::Unsupported("a multi-line string")));
                }
                self.literal_string().map(Value::String)
            }
            Some('[') => self.array(depth + 1),
            Some('{') => self.inline_table(depth + 1),
            Some('t') if self.starts_with("true") => {
                self.pos += 4;
                Ok(Value::Boolean(true))
            }
            Some('f') if self.starts_with("false") => {
                self.pos += 5;
                Ok(Value::Boolean(false))
            }
            Some('i' | 'n') if self.starts_with("inf") || self.starts_with("nan") => {
                Err(self.error(ErrorKind::Unsupported("a floating-point number")))
            }
            Some('+' | '-' | '0'..='9') => self.number(),
            Some(_) => Err(self.unexpected()),
        }
    }

    fn number(&mut self) -> Result<Value, Error> {
        let start = self.pos;
        let mut end = self.pos;
        for c in self.text[self.pos..].chars() {
            if c.is_ascii_alphanumeric() || matches!(c, '+' | '-' | '_' | '.' | ':') {
                end += c.len_utf8();
            } else {
                break;
            }
        }
        let word = &self.text[start..end];
        let unsigned = word.strip_prefix(['+', '-']).unwrap_or(word);
        if unsigned.starts_with("inf") || unsigned.starts_with("nan") {
            return Err(self.error(ErrorKind::Unsupported("a floating-point number")));
        }
        if unsigned.starts_with("0x") || unsigned.starts_with("0o") || unsigned.starts_with("0b") {
            return Err(self.error(ErrorKind::Unsupported("a hexadecimal, octal or binary integer")));
        }
        if unsigned.contains([':']) || (unsigned.len() > 4 && unsigned.as_bytes()[4] == b'-') {
            return Err(self.error(ErrorKind::Unsupported("a date or time")));
        }
        if unsigned.contains(['.', 'e', 'E']) {
            return Err(self.error(ErrorKind::Unsupported("a floating-point number")));
        }
        // Decimal: no leading zero, `_` only between digits.
        let bytes = unsigned.as_bytes();
        let valid = !bytes.is_empty()
            && bytes[0].is_ascii_digit()
            && bytes[bytes.len() - 1].is_ascii_digit()
            && !(bytes[0] == b'0' && bytes.len() > 1)
            && bytes.iter().all(|b| b.is_ascii_digit() || *b == b'_')
            && !unsigned.contains("__");
        if !valid {
            return Err(self.error(ErrorKind::BadInteger));
        }
        let negative = word.starts_with('-');
        let mut value: i64 = 0;
        for b in bytes.iter().filter(|b| b.is_ascii_digit()) {
            let digit = i64::from(b - b'0');
            value = value
                .checked_mul(10)
                .and_then(|v| if negative { v.checked_sub(digit) } else { v.checked_add(digit) })
                .ok_or_else(|| self.error(ErrorKind::IntegerOverflow))?;
        }
        self.pos = end;
        Ok(Value::Integer(value))
    }

    fn basic_string(&mut self) -> Result<String, Error> {
        self.bump(); // opening quote
        let mut out = String::new();
        loop {
            match self.peek() {
                None | Some('\n') => return Err(self.error(ErrorKind::UnexpectedEnd)),
                Some('"') => {
                    self.bump();
                    return Ok(out);
                }
                Some('\\') => {
                    self.bump();
                    let c = match self.peek() {
                        Some('b') => '\u{8}',
                        Some('t') => '\t',
                        Some('n') => '\n',
                        Some('f') => '\u{c}',
                        Some('r') => '\r',
                        Some('"') => '"',
                        Some('\\') => '\\',
                        Some('u') => {
                            out.push(self.unicode_escape(4)?);
                            continue;
                        }
                        Some('U') => {
                            out.push(self.unicode_escape(8)?);
                            continue;
                        }
                        _ => return Err(self.error(ErrorKind::BadEscape)),
                    };
                    self.bump();
                    out.push(c);
                }
                Some(c) if c.is_control() && c != '\t' => {
                    return Err(self.error(ErrorKind::ControlCharacter));
                }
                Some(c) => {
                    self.bump();
                    out.push(c);
                }
            }
        }
    }

    /// At the `u` or `U` of an escape: its hex digits as one Unicode scalar value. A
    /// bad digit is reported where it is; a value that is not a scalar value (a
    /// surrogate, or above U+10FFFF) at the `u`.
    fn unicode_escape(&mut self, digits: usize) -> Result<char, Error> {
        let start = self.pos;
        self.bump();
        let mut code: u32 = 0;
        for _ in 0..digits {
            let digit = self
                .peek()
                .and_then(|c| c.to_digit(16))
                .ok_or_else(|| self.error(ErrorKind::BadEscape))?;
            code = code * 16 + digit;
            self.bump();
        }
        char::from_u32(code).ok_or_else(|| self.error_at(start, ErrorKind::BadEscape))
    }

    fn literal_string(&mut self) -> Result<String, Error> {
        self.bump(); // opening quote
        let start = self.pos;
        loop {
            match self.peek() {
                None | Some('\n') => return Err(self.error(ErrorKind::UnexpectedEnd)),
                Some('\'') => {
                    let text = String::from(&self.text[start..self.pos]);
                    self.bump();
                    return Ok(text);
                }
                Some(c) if c.is_control() && c != '\t' => {
                    return Err(self.error(ErrorKind::ControlCharacter));
                }
                Some(_) => self.bump(),
            }
        }
    }

    fn array(&mut self, depth: usize) -> Result<Value, Error> {
        if depth > MAX_DEPTH {
            return Err(self.error(ErrorKind::TooDeep));
        }
        self.bump(); // '['
        let mut items = Vec::new();
        loop {
            self.skip_blank()?;
            if self.peek() == Some(']') {
                self.bump();
                return Ok(Value::Array(items));
            }
            items.push(self.value(depth)?);
            self.skip_blank()?;
            match self.peek() {
                Some(',') => self.bump(),
                Some(']') => {
                    self.bump();
                    return Ok(Value::Array(items));
                }
                _ => return Err(self.unexpected()),
            }
        }
    }

    /// `{ key = value, ... }` on one line, simple keys only, no trailing comma.
    fn inline_table(&mut self, depth: usize) -> Result<Value, Error> {
        if depth > MAX_DEPTH {
            return Err(self.error(ErrorKind::TooDeep));
        }
        self.bump(); // '{'
        let mut table = Table::new();
        self.skip_spaces();
        if self.peek() == Some('}') {
            self.bump();
            return Ok(Value::Table(table));
        }
        loop {
            self.skip_spaces();
            let at = self.pos;
            let (key, value) = self.key_value(depth)?;
            let [key] = <[String; 1]>::try_from(key)
                .map_err(|_| self.error_at(at, ErrorKind::Unsupported("a dotted key in an inline table")))?;
            if table.contains_key(&key) {
                return Err(self.error_at(at, ErrorKind::DuplicateKey));
            }
            table.insert(key, value);
            self.skip_spaces();
            match self.peek() {
                Some(',') => self.bump(),
                Some('}') => {
                    self.bump();
                    return Ok(Value::Table(table));
                }
                _ => return Err(self.unexpected()),
            }
        }
    }
}

/// Inserts `key = value` into `table`, creating tables for the leading parts of a
/// dotted key. Those may extend tables made by dotted keys, never other tables.
fn insert_dotted(mut table: &mut TableNode, key: Vec<String>, value: Value) -> Result<(), ErrorKind> {
    let Some((last, parents)) = key.split_last() else {
        return Err(ErrorKind::DuplicateKey);
    };
    for part in parents {
        let node = table
            .entries
            .entry(part.clone())
            .or_insert_with(|| Node::Table(TableNode::new(Kind::Dotted)));
        table = match node {
            Node::Table(t) if t.kind == Kind::Dotted => t,
            Node::Table(_) => return Err(ErrorKind::TableRedefined),
            Node::ArrayOfTables(_) | Node::Value(_) => return Err(ErrorKind::NotATable),
        };
    }
    if table.entries.contains_key(last) {
        return Err(ErrorKind::DuplicateKey);
    }
    table.entries.insert(last.clone(), Node::Value(value));
    Ok(())
}
