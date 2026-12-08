//! An incremental HTTP/1.1 response parser for hostile input (Stage 8 #10, D-092;
//! RFC 9112 message syntax, RFC 9110 semantics).
//!
//! The parser does no I/O: [`ResponseParser::advance`] takes whatever bytes arrived
//! and reports the head, body data (as slices of the input) and the end of the
//! message; [`ResponseParser::finish`] is called when the connection closes. The
//! result does not depend on how the input is split into pieces.
//!
//! Accepted: `HTTP/1.x` status lines; field lines `name: value` with CRLF line ends;
//! one `Content-Length`; `Transfer-Encoding: chunked` (only that coding) with
//! bounded chunk lines, extensions and trailers; a close-delimited body; no body for
//! 1xx, 204 and 304. Interim 1xx responses (not 101) are skipped. Everything that
//! could make two parsers disagree about where a message ends is refused with its
//! own [`ParseError`]: both `Content-Length` and `Transfer-Encoding`, repeated or
//! list-valued `Content-Length`, other transfer codings, bare CR or LF, whitespace
//! before a colon and obs-fold.

use alloc::string::String;
use alloc::vec::Vec;
use core::fmt;

/// The longest response head (status line, fields and the empty line), in bytes.
pub const MAX_HEAD: usize = 16 * 1024;
/// The most field lines in one head.
pub const MAX_FIELDS: usize = 64;
/// The most interim (1xx) responses before the final one.
pub const MAX_INTERIM: usize = 4;
/// The longest chunk-size line (size and extensions, without CRLF).
pub const MAX_CHUNK_LINE: usize = 1024;
/// The longest trailer section (field lines with their CRLFs), in bytes.
pub const MAX_TRAILER: usize = 4096;
/// The most trailer field lines.
pub const MAX_TRAILER_FIELDS: usize = 16;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ParseError {
    /// The connection closed before the first byte of a response.
    NoResponse,
    /// The connection closed before the end of the message.
    Truncated,
    /// The head is longer than [`MAX_HEAD`].
    HeadTooLarge,
    /// More than [`MAX_FIELDS`] field lines.
    TooManyFields,
    /// More than [`MAX_INTERIM`] 1xx responses.
    TooManyInterim,
    /// A line ends in a bare LF, or contains a bare CR.
    BadLineEnding,
    /// Not `HTTP/1.x SP 3DIGIT [SP reason]`.
    BadStatusLine,
    /// An HTTP major version other than 1.
    UnsupportedVersion,
    /// A status code outside 100-599.
    BadStatusCode,
    /// 101 Switching Protocols, which was never asked for.
    SwitchingProtocols,
    /// A field line starting with whitespace (obs-fold, RFC 9112 §5.2).
    ObsFold,
    /// A field line without a colon.
    MissingColon,
    /// An empty field name or one with a character that is not a token character.
    BadFieldName,
    /// Whitespace between a field name and its colon (RFC 9112 §5.1).
    SpaceBeforeColon,
    /// A control character in a field value.
    BadFieldValue,
    /// `Content-Length` that is not decimal digits or does not fit in 64 bits.
    BadContentLength,
    /// More than one `Content-Length` field (even with equal values).
    DuplicateContentLength,
    /// Both `Content-Length` and `Transfer-Encoding`.
    ContentLengthWithTransferEncoding,
    /// `Transfer-Encoding` other than exactly `chunked`.
    UnsupportedTransferCoding,
    /// `Transfer-Encoding` in an HTTP/1.0 response.
    TransferEncodingInHttp10,
    /// A chunk size that is not hexadecimal digits or does not fit in 64 bits.
    BadChunkSize,
    /// A chunk-size line longer than [`MAX_CHUNK_LINE`].
    ChunkLineTooLong,
    /// A malformed chunk extension.
    BadChunkExtension,
    /// Chunk data not followed by CRLF.
    BadChunkEnd,
    /// A trailer section over [`MAX_TRAILER`] bytes or [`MAX_TRAILER_FIELDS`] fields.
    TrailerTooLarge,
}

impl ParseError {
    /// A fixed English text.
    pub fn text(self) -> &'static str {
        match self {
            Self::NoResponse => "connection closed without a response",
            Self::Truncated => "connection closed before the end of the response",
            Self::HeadTooLarge => "response header too large",
            Self::TooManyFields => "too many response header fields",
            Self::TooManyInterim => "too many interim (1xx) responses",
            Self::BadLineEnding => "bare CR or LF in the response",
            Self::BadStatusLine => "malformed status line",
            Self::UnsupportedVersion => "unsupported HTTP version",
            Self::BadStatusCode => "invalid status code",
            Self::SwitchingProtocols => "unexpected 101 Switching Protocols",
            Self::ObsFold => "folded header line (obs-fold)",
            Self::MissingColon => "header line without a colon",
            Self::BadFieldName => "invalid header field name",
            Self::SpaceBeforeColon => "whitespace before a header colon",
            Self::BadFieldValue => "control character in a header value",
            Self::BadContentLength => "invalid Content-Length",
            Self::DuplicateContentLength => "more than one Content-Length",
            Self::ContentLengthWithTransferEncoding => {
                "both Content-Length and Transfer-Encoding"
            }
            Self::UnsupportedTransferCoding => "unsupported Transfer-Encoding",
            Self::TransferEncodingInHttp10 => "Transfer-Encoding in an HTTP/1.0 response",
            Self::BadChunkSize => "invalid chunk size",
            Self::ChunkLineTooLong => "chunk-size line too long",
            Self::BadChunkExtension => "invalid chunk extension",
            Self::BadChunkEnd => "chunk data not followed by CRLF",
            Self::TrailerTooLarge => "trailer section too large",
        }
    }
}

impl fmt::Display for ParseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.text())
    }
}

/// How the body of the final response is delimited (RFC 9112 §6.3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Framing {
    /// No body (1xx, 204, 304).
    None,
    /// `Content-Length` bytes.
    Length(u64),
    /// `Transfer-Encoding: chunked`.
    Chunked,
    /// Everything until the connection closes.
    Close,
}

/// The head of the final response.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Head {
    pub status: u16,
    /// 0 for HTTP/1.0, 1 for HTTP/1.1 and later 1.x.
    pub minor: u8,
    pub framing: Framing,
    /// Field names in lower case, values without surrounding whitespace.
    fields: Vec<(String, Vec<u8>)>,
}

/// A field that is required to appear at most once.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Single<'a> {
    Absent,
    One(&'a [u8]),
    Repeated,
}

impl Head {
    /// Every value of the field `name` (lower case), in order.
    pub fn values<'a>(&'a self, name: &'a str) -> impl Iterator<Item = &'a [u8]> + 'a {
        self.fields.iter().filter(move |(n, _)| n == name).map(|(_, v)| v.as_slice())
    }

    /// The field `name` (lower case) if it appears once.
    pub fn single(&self, name: &str) -> Single<'_> {
        let mut values = self.fields.iter().filter(|(n, _)| n == name).map(|(_, v)| v.as_slice());
        match (values.next(), values.next()) {
            (None, _) => Single::Absent,
            (Some(v), None) => Single::One(v),
            (Some(_), Some(_)) => Single::Repeated,
        }
    }
}

/// What a call to [`ResponseParser::advance`] produced.
#[derive(Debug, PartialEq, Eq)]
pub enum Step<'a> {
    /// All input was consumed; more is needed.
    NeedMore,
    /// The final head is complete: see [`ResponseParser::head`].
    Head,
    /// Body bytes, a slice of the input.
    Data(&'a [u8]),
    /// The message is complete. Further input is not read.
    Done,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    Head,
    Length(u64),
    Close,
    /// Collecting a chunk-size line in `line`.
    ChunkLine,
    ChunkData(u64),
    ChunkCr,
    ChunkLf,
    /// Collecting trailer lines in `line`; `total` bytes and `fields` so far.
    Trailer { total: usize, fields: usize },
    Done,
}

/// Parses one response. See the module documentation.
pub struct ResponseParser {
    state: State,
    /// Head bytes, or the current chunk-size or trailer line.
    line: Vec<u8>,
    interim: usize,
    seen: bool,
    head: Option<Head>,
}

impl Default for ResponseParser {
    fn default() -> Self {
        Self::new()
    }
}

fn is_tchar(b: u8) -> bool {
    b.is_ascii_alphanumeric()
        || matches!(
            b,
            b'!' | b'#' | b'$' | b'%' | b'&' | b'\'' | b'*' | b'+' | b'-' | b'.' | b'^' | b'_'
                | b'`' | b'|' | b'~'
        )
}

fn is_ows(b: u8) -> bool {
    b == b' ' || b == b'\t'
}

fn trim_ows(mut v: &[u8]) -> &[u8] {
    while let [first, rest @ ..] = v {
        if !is_ows(*first) {
            break;
        }
        v = rest;
    }
    while let [rest @ .., last] = v {
        if !is_ows(*last) {
            break;
        }
        v = rest;
    }
    v
}

/// One or more decimal digits whose value fits in a u64; leading zeros are allowed
/// (RFC 9110 `1*DIGIT`). The input is bounded by the head size.
pub fn parse_decimal(text: &[u8]) -> Option<u64> {
    if text.is_empty() {
        return None;
    }
    let mut value: u64 = 0;
    for &b in text {
        if !b.is_ascii_digit() {
            return None;
        }
        value = value.checked_mul(10)?.checked_add(u64::from(b - b'0'))?;
    }
    Some(value)
}

/// Parses one field line (without CRLF) into a lower-case name and trimmed value.
fn parse_field(line: &[u8]) -> Result<(String, Vec<u8>), ParseError> {
    if line.first().is_some_and(|&b| is_ows(b)) {
        return Err(ParseError::ObsFold);
    }
    let Some(colon) = line.iter().position(|&b| b == b':') else {
        return Err(ParseError::MissingColon);
    };
    let name = &line[..colon];
    if name.is_empty() {
        return Err(ParseError::BadFieldName);
    }
    if name.last().is_some_and(|&b| is_ows(b)) {
        return Err(ParseError::SpaceBeforeColon);
    }
    if !name.iter().all(|&b| is_tchar(b)) {
        return Err(ParseError::BadFieldName);
    }
    let value = trim_ows(&line[colon + 1..]);
    if !value.iter().all(|&b| b == b'\t' || b == b' ' || (0x21..=0x7e).contains(&b) || b >= 0x80) {
        return Err(ParseError::BadFieldValue);
    }
    let name = name.iter().map(|&b| char::from(b.to_ascii_lowercase())).collect();
    Ok((name, value.to_vec()))
}

/// Splits `text` (no CRLF at the end) into lines at CRLF; a bare CR is an error.
fn lines(text: &[u8]) -> Result<Vec<&[u8]>, ParseError> {
    let mut out = Vec::new();
    let mut start = 0;
    let mut i = 0;
    while i < text.len() {
        if text[i] == b'\r' {
            if text.get(i + 1) != Some(&b'\n') {
                return Err(ParseError::BadLineEnding);
            }
            out.push(&text[start..i]);
            i += 2;
            start = i;
        } else {
            i += 1;
        }
    }
    out.push(&text[start..]);
    Ok(out)
}

/// `HTTP/1.x SP 3DIGIT [SP reason]`; returns (minor, status).
fn parse_status_line(line: &[u8]) -> Result<(u8, u16), ParseError> {
    let Some(rest) = line.strip_prefix(b"HTTP/") else {
        return Err(ParseError::BadStatusLine);
    };
    let [major, b'.', minor, rest @ ..] = rest else {
        return Err(ParseError::BadStatusLine);
    };
    if !major.is_ascii_digit() || !minor.is_ascii_digit() {
        return Err(ParseError::BadStatusLine);
    }
    if *major != b'1' {
        return Err(ParseError::UnsupportedVersion);
    }
    let [b' ', d1, d2, d3, reason @ ..] = rest else {
        return Err(ParseError::BadStatusLine);
    };
    if !(d1.is_ascii_digit() && d2.is_ascii_digit() && d3.is_ascii_digit()) {
        return Err(ParseError::BadStatusLine);
    }
    if let [first, text @ ..] = reason {
        let ok = *first == b' '
            && text.iter().all(|&b| b == b'\t' || b == b' ' || (0x21..=0x7e).contains(&b) || b >= 0x80);
        if !ok {
            return Err(ParseError::BadStatusLine);
        }
    }
    let status = u16::from(d1 - b'0') * 100 + u16::from(d2 - b'0') * 10 + u16::from(d3 - b'0');
    if !(100..=599).contains(&status) {
        return Err(ParseError::BadStatusCode);
    }
    Ok((u8::from(*minor != b'0'), status))
}

/// The framing of a final response with these fields (RFC 9112 §6.3).
fn framing(status: u16, minor: u8, fields: &[(String, Vec<u8>)]) -> Result<Framing, ParseError> {
    let lengths: Vec<&[u8]> =
        fields.iter().filter(|(n, _)| n == "content-length").map(|(_, v)| v.as_slice()).collect();
    let codings: Vec<&[u8]> =
        fields.iter().filter(|(n, _)| n == "transfer-encoding").map(|(_, v)| v.as_slice()).collect();
    if !lengths.is_empty() && !codings.is_empty() {
        return Err(ParseError::ContentLengthWithTransferEncoding);
    }
    if lengths.len() > 1 {
        return Err(ParseError::DuplicateContentLength);
    }
    let length = match lengths.first() {
        Some(v) => Some(parse_decimal(v).ok_or(ParseError::BadContentLength)?),
        None => None,
    };
    if !codings.is_empty() {
        if minor == 0 {
            return Err(ParseError::TransferEncodingInHttp10);
        }
        let mut chunked = 0;
        for value in &codings {
            for element in value.split(|&b| b == b',') {
                let element = trim_ows(element);
                // Empty list elements are allowed and ignored (RFC 9110 §5.6.1.2).
                if element.is_empty() {
                    continue;
                }
                if !element.eq_ignore_ascii_case(b"chunked") {
                    return Err(ParseError::UnsupportedTransferCoding);
                }
                chunked += 1;
            }
        }
        if chunked != 1 {
            return Err(ParseError::UnsupportedTransferCoding);
        }
    }
    if status < 200 || status == 204 || status == 304 {
        return Ok(Framing::None);
    }
    Ok(match (length, codings.is_empty()) {
        (_, false) => Framing::Chunked,
        (Some(n), true) => Framing::Length(n),
        (None, true) => Framing::Close,
    })
}

/// A chunk-size line without CRLF: the size, after checking the extensions.
fn parse_chunk_line(line: &[u8]) -> Result<u64, ParseError> {
    // chunk-size = 1*HEXDIG: leading zeros are allowed; the value must fit in 64 bits.
    let digits = line.iter().take_while(|b| b.is_ascii_hexdigit()).count();
    if digits == 0 {
        return Err(ParseError::BadChunkSize);
    }
    let mut size: u64 = 0;
    for &b in &line[..digits] {
        let nibble = match b {
            b'0'..=b'9' => b - b'0',
            b'a'..=b'f' => b - b'a' + 10,
            _ => b - b'A' + 10,
        };
        if size >> 60 != 0 {
            return Err(ParseError::BadChunkSize);
        }
        size = (size << 4) | u64::from(nibble);
    }
    // chunk-ext = *( BWS ";" BWS name [ BWS "=" BWS ( token / quoted-string ) ] )
    let ext = &line[digits..];
    let mut i = 0;
    let skip_ws = |i: &mut usize| {
        while ext.get(*i).is_some_and(|&b| is_ows(b)) {
            *i += 1;
        }
    };
    loop {
        let before = i;
        skip_ws(&mut i);
        match ext.get(i) {
            // Whitespace is allowed only around ';' and '=' (BWS), not at the end.
            None if i != before => return Err(ParseError::BadChunkExtension),
            None => return Ok(size),
            Some(b';') => i += 1,
            Some(_) => {
                // Only whitespace directly after the digits is BWS; anything else
                // there is a bad size (for example "1x").
                return Err(if i == 0 { ParseError::BadChunkSize } else { ParseError::BadChunkExtension });
            }
        }
        skip_ws(&mut i);
        let start = i;
        while ext.get(i).is_some_and(|&b| is_tchar(b)) {
            i += 1;
        }
        if i == start {
            return Err(ParseError::BadChunkExtension);
        }
        let mut j = i;
        skip_ws(&mut j);
        if ext.get(j) != Some(&b'=') {
            continue;
        }
        i = j + 1;
        skip_ws(&mut i);
        if ext.get(i) == Some(&b'"') {
            i += 1;
            loop {
                match ext.get(i) {
                    None => return Err(ParseError::BadChunkExtension),
                    Some(b'"') => {
                        i += 1;
                        break;
                    }
                    Some(b'\\') => {
                        let ok = ext
                            .get(i + 1)
                            .is_some_and(|&b| b == b'\t' || b == b' ' || (0x21..=0x7e).contains(&b) || b >= 0x80);
                        if !ok {
                            return Err(ParseError::BadChunkExtension);
                        }
                        i += 2;
                    }
                    Some(&b) if b == b'\t' || b == b' ' || b == 0x21 || (0x23..=0x7e).contains(&b) || b >= 0x80 => {
                        i += 1;
                    }
                    Some(_) => return Err(ParseError::BadChunkExtension),
                }
            }
        } else {
            let start = i;
            while ext.get(i).is_some_and(|&b| is_tchar(b)) {
                i += 1;
            }
            if i == start {
                return Err(ParseError::BadChunkExtension);
            }
        }
    }
}

impl ResponseParser {
    pub fn new() -> Self {
        ResponseParser { state: State::Head, line: Vec::new(), interim: 0, seen: false, head: None }
    }

    /// The final head, once [`Step::Head`] has been returned.
    pub fn head(&self) -> Option<&Head> {
        self.head.as_ref()
    }

    /// Whether the message is complete.
    pub fn is_done(&self) -> bool {
        self.state == State::Done
    }

    /// Consumes a prefix of `input`; returns its length and what it produced.
    /// [`Step::NeedMore`] means all of `input` was consumed. After an error the
    /// parser must not be used again.
    pub fn advance<'a>(&mut self, input: &'a [u8]) -> Result<(usize, Step<'a>), ParseError> {
        match self.state {
            State::Head => self.advance_head(input),
            State::Length(0) => {
                self.state = State::Done;
                Ok((0, Step::Done))
            }
            State::Length(left) => {
                if input.is_empty() {
                    return Ok((0, Step::NeedMore));
                }
                let n = usize::try_from(left).map_or(input.len(), |left| left.min(input.len()));
                self.state = State::Length(left - n as u64);
                Ok((n, Step::Data(&input[..n])))
            }
            State::Close => {
                if input.is_empty() {
                    Ok((0, Step::NeedMore))
                } else {
                    Ok((input.len(), Step::Data(input)))
                }
            }
            State::ChunkData(left) => {
                if input.is_empty() {
                    return Ok((0, Step::NeedMore));
                }
                let n = usize::try_from(left).map_or(input.len(), |left| left.min(input.len()));
                let left = left - n as u64;
                self.state = if left == 0 { State::ChunkCr } else { State::ChunkData(left) };
                Ok((n, Step::Data(&input[..n])))
            }
            State::ChunkLine | State::ChunkCr | State::ChunkLf | State::Trailer { .. } => {
                self.advance_chunk_framing(input)
            }
            State::Done => Ok((0, Step::Done)),
        }
    }

    fn advance_head<'a>(&mut self, input: &'a [u8]) -> Result<(usize, Step<'a>), ParseError> {
        let mut used = 0;
        while used < input.len() {
            let b = input[used];
            used += 1;
            self.seen = true;
            if b == b'\n' && self.line.last() != Some(&b'\r') {
                return Err(ParseError::BadLineEnding);
            }
            if self.line.len() >= MAX_HEAD {
                return Err(ParseError::HeadTooLarge);
            }
            self.line.push(b);
            if !self.line.ends_with(b"\r\n\r\n") {
                continue;
            }
            let head = self.parse_head()?;
            self.line.clear();
            if head.status < 200 {
                // An interim response: skip it and parse the next head (RFC 9110 §15.2).
                self.interim += 1;
                if self.interim > MAX_INTERIM {
                    return Err(ParseError::TooManyInterim);
                }
                continue;
            }
            self.state = match head.framing {
                Framing::None => State::Length(0),
                Framing::Length(n) => State::Length(n),
                Framing::Chunked => State::ChunkLine,
                Framing::Close => State::Close,
            };
            self.head = Some(head);
            return Ok((used, Step::Head));
        }
        Ok((used, Step::NeedMore))
    }

    fn parse_head(&self) -> Result<Head, ParseError> {
        let text = &self.line[..self.line.len() - 4];
        let all = lines(text)?;
        let (status_line, field_lines) = all.split_first().ok_or(ParseError::BadStatusLine)?;
        let (minor, status) = parse_status_line(status_line)?;
        if status == 101 {
            return Err(ParseError::SwitchingProtocols);
        }
        if field_lines.len() > MAX_FIELDS {
            return Err(ParseError::TooManyFields);
        }
        let mut fields = Vec::with_capacity(field_lines.len());
        for line in field_lines {
            fields.push(parse_field(line)?);
        }
        let framing = if status < 200 { Framing::None } else { framing(status, minor, &fields)? };
        Ok(Head { status, minor, framing, fields })
    }

    /// Chunk-size lines, the CRLF after chunk data, and the trailer section.
    fn advance_chunk_framing<'a>(&mut self, input: &'a [u8]) -> Result<(usize, Step<'a>), ParseError> {
        let mut used = 0;
        while used < input.len() {
            let b = input[used];
            used += 1;
            match self.state {
                State::ChunkCr => {
                    if b != b'\r' {
                        return Err(ParseError::BadChunkEnd);
                    }
                    self.state = State::ChunkLf;
                }
                State::ChunkLf => {
                    if b != b'\n' {
                        return Err(ParseError::BadChunkEnd);
                    }
                    self.state = State::ChunkLine;
                }
                State::ChunkLine => {
                    if b == b'\n' {
                        let Some((b'\r', line)) = self.line.split_last() else {
                            return Err(ParseError::BadLineEnding);
                        };
                        if line.contains(&b'\r') {
                            return Err(ParseError::BadLineEnding);
                        }
                        let size = parse_chunk_line(line)?;
                        self.line.clear();
                        if size == 0 {
                            self.state = State::Trailer { total: 0, fields: 0 };
                            continue;
                        }
                        // The data is handed back by `advance`, as a slice of the input.
                        self.state = State::ChunkData(size);
                        let (n, step) = self.advance(&input[used..])?;
                        return Ok((used + n, step));
                    }
                    // Room for the line and its CR.
                    if self.line.len() > MAX_CHUNK_LINE {
                        return Err(ParseError::ChunkLineTooLong);
                    }
                    self.line.push(b);
                }
                State::Trailer { total, fields } => {
                    let total = total + 1;
                    if b == b'\n' {
                        let Some((b'\r', line)) = self.line.split_last() else {
                            return Err(ParseError::BadLineEnding);
                        };
                        if line.contains(&b'\r') {
                            return Err(ParseError::BadLineEnding);
                        }
                        if line.is_empty() {
                            self.line.clear();
                            self.state = State::Done;
                            return Ok((used, Step::Done));
                        }
                        parse_field(line)?;
                        let fields = fields + 1;
                        if fields > MAX_TRAILER_FIELDS {
                            return Err(ParseError::TrailerTooLarge);
                        }
                        self.line.clear();
                        self.state = State::Trailer { total, fields };
                        continue;
                    }
                    if total > MAX_TRAILER {
                        return Err(ParseError::TrailerTooLarge);
                    }
                    self.line.push(b);
                    self.state = State::Trailer { total, fields };
                }
                // Only the four states above reach this function.
                _ => return Err(ParseError::Truncated),
            }
        }
        Ok((used, Step::NeedMore))
    }

    /// The connection was closed: the end of a close-delimited body, or an error.
    pub fn finish(&mut self) -> Result<(), ParseError> {
        match self.state {
            State::Close | State::Done | State::Length(0) => {
                self.state = State::Done;
                Ok(())
            }
            State::Head if !self.seen => Err(ParseError::NoResponse),
            _ => Err(ParseError::Truncated),
        }
    }
}

/// A `Content-Range` value (RFC 9110 §14.4) for a single-part 206 or a 416.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ContentRange {
    /// `bytes FIRST-LAST/COMPLETE` (`None` for `*`).
    Range { first: u64, last: u64, complete: Option<u64> },
    /// `bytes */COMPLETE`.
    Unsatisfied { complete: u64 },
}

/// Parses `Content-Range`; `None` for anything malformed or inconsistent. A range is
/// accepted only if `first <= last`, its exclusive end `last + 1` fits in a u64, and
/// a stated complete length exceeds `last`.
pub fn parse_content_range(value: &[u8]) -> Option<ContentRange> {
    let (unit, rest) = value.split_at(value.iter().position(|&b| b == b' ')?);
    if !unit.eq_ignore_ascii_case(b"bytes") {
        return None;
    }
    let rest = &rest[1..];
    let slash = rest.iter().position(|&b| b == b'/')?;
    let (range, complete) = (&rest[..slash], &rest[slash + 1..]);
    if range == b"*" {
        return Some(ContentRange::Unsatisfied { complete: parse_decimal(complete)? });
    }
    let dash = range.iter().position(|&b| b == b'-')?;
    let first = parse_decimal(&range[..dash])?;
    let last = parse_decimal(&range[dash + 1..])?;
    let complete = if complete == b"*" { None } else { Some(parse_decimal(complete)?) };
    if last < first || last == u64::MAX || complete.is_some_and(|c| last >= c) {
        return None;
    }
    Some(ContentRange::Range { first, last, complete })
}
