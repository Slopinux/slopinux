//! Drives `spam::http_response::ResponseParser` over input cut into pieces, for the
//! unit cases and the generated-input test (Stage 8 #10, D-092).
use alloc::vec::Vec;
use spam::http_response::{Framing, ParseError, ResponseParser, Step};

/// What the parser made of one input.
#[derive(Debug, PartialEq, Eq)]
pub struct Parsed {
    pub status: Option<u16>,
    pub framing: Option<Framing>,
    pub body: Vec<u8>,
    /// The message ended (end of framing, or the close for a close-delimited body).
    pub done: bool,
    /// Bytes of the input the parser consumed.
    pub consumed: usize,
}

/// Feeds `input` in pieces whose sizes come from `piece` (clamped to 1..=left),
/// then reports the connection closing if `eof`.
pub fn drive(input: &[u8], piece: &mut dyn FnMut() -> usize, eof: bool) -> Result<Parsed, ParseError> {
    let mut parser = ResponseParser::new();
    let mut parsed = Parsed { status: None, framing: None, body: Vec::new(), done: false, consumed: 0 };
    let mut rest = input;
    'outer: while !rest.is_empty() {
        let n = piece().clamp(1, rest.len());
        let mut chunk = &rest[..n];
        rest = &rest[n..];
        loop {
            let (used, step) = parser.advance(chunk)?;
            if used > chunk.len() {
                // An impossible report; make it visible as a mismatch.
                parsed.consumed = usize::MAX;
                return Ok(parsed);
            }
            parsed.consumed += used;
            chunk = &chunk[used..];
            match step {
                Step::NeedMore => {
                    if !chunk.is_empty() {
                        parsed.consumed = usize::MAX;
                        return Ok(parsed);
                    }
                    break;
                }
                Step::Head => {
                    let head = parser.head().expect("head after Step::Head");
                    parsed.status = Some(head.status);
                    parsed.framing = Some(head.framing);
                }
                Step::Data(data) => parsed.body.extend_from_slice(data),
                Step::Done => {
                    parsed.done = true;
                    break 'outer;
                }
            }
        }
    }
    if !parsed.done {
        // Input may end exactly after a head with no body; ask once more.
        if let Ok((0, Step::Done)) = parser.advance(&[]) {
            parsed.done = true;
        } else if eof {
            parser.finish()?;
            parsed.done = true;
        }
    }
    Ok(parsed)
}

/// The whole input in one piece.
pub fn whole(input: &[u8], eof: bool) -> Result<Parsed, ParseError> {
    drive(input, &mut || usize::MAX, eof)
}

/// One byte at a time.
pub fn bytewise(input: &[u8], eof: bool) -> Result<Parsed, ParseError> {
    drive(input, &mut || 1, eof)
}
