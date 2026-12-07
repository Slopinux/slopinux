//! Stage 8 #10 (D-092): generated inputs for the URL parser and the HTTP response
//! parser (criterion 3). Half the inputs come from a grammar, half are mutations.
//!
//! URLs: a URL that parses prints to text that parses back to the same URL, never
//! longer than MAX_URL, and its request bytes have exactly the fixed lines (no CR, LF
//! or space can be injected); a joined reference obeys the same rules.
//!
//! Responses: each input is parsed whole, one byte at a time and in random pieces;
//! the three results must be identical (value or error). A generated response that
//! was not mutated must parse to exactly the body the generator framed. The parser
//! never reports more body than input, a `Content-Length` body is exactly that long,
//! and inputs far beyond the head bound end in an error, never in growth.
//!
//! Numbers (review of PR #111): the first version generated only small lengths and
//! chunk sizes and never a `Content-Range`, which `Transfer` parses after the parser,
//! so it could not reach the overflow on `bytes N-18446744073709551615/*`. Every
//! numeric field now often gets an edge value (0, 1, 2^63-1, 2^63, 2^64-2, 2^64-1,
//! 2^64, 20 and more digits, long leading zeros; the same for hex chunk sizes), and
//! each input also checks `parse_content_range` against an oracle computed
//! independently in 128 bits, including that every accepted range has a
//! representable exclusive end and length.
use super::http_fixture::{bytewise, drive, whole};
use super::{hex, mutate, Rng};
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use spam::http::request;
use spam::http_response::{parse_content_range, ContentRange, Framing, ParseError, MAX_HEAD};
use spam::url::{Url, MAX_URL};

fn gen_url(rng: &mut Rng) -> String {
    const SCHEMES: &[&str] = &["https", "ftp", "", "hTtP", "HTTP"];
    const GOOD_HOSTS: &[&str] = &["example.com", "127.0.0.1", "[::1]", "[fe80::1:2]", "a-b.c", "x", "localhost"];
    const BAD_HOSTS: &[&str] = &["-bad", "a..b", "", "h%41", "user@h", "[v1.x]", "a_b", "[::1"];
    const GOOD_SEGMENTS: &[&str] = &["a", ".", "..", "%41", "~u", "b;c=d", "", "@:!$", "x.slpkg"];
    const BAD_SEGMENTS: &[&str] = &["%zz", "x y", "\u{e9}", "%", "<"];
    let mut url = String::new();
    url.push_str(if rng.chance(80) { "http" } else { rng.pick(SCHEMES) });
    url.push_str(if rng.chance(90) { "://" } else { rng.pick(&[":", ":/", ":///"]) });
    url.push_str(if rng.chance(85) { rng.pick(GOOD_HOSTS) } else { rng.pick(BAD_HOSTS) });
    if rng.chance(30) {
        url.push(':');
        url.push_str(&format!("{}", rng.below(70_000)));
    }
    let segment = |rng: &mut Rng| -> &'static str {
        if rng.chance(90) { rng.pick(GOOD_SEGMENTS) } else { rng.pick(BAD_SEGMENTS) }
    };
    for _ in 0..rng.below(5) {
        url.push('/');
        url.push_str(segment(rng));
    }
    if rng.chance(30) {
        url.push('?');
        url.push_str(segment(rng));
    }
    if rng.chance(20) {
        url.push('#');
        url.push_str(segment(rng));
    }
    url
}

fn gen_reference(rng: &mut Rng) -> String {
    const REFS: &[&str] = &[
        "g", "./g", "../g", "/g", "//h2/x", "?q", "#f", "", "..", "../../../..", "g/../../h", "http://o/x",
        "https://o/", "//u@h/", "a b", "%",
    ];
    let mut r = String::from(*rng.pick(REFS));
    if rng.chance(30) {
        r.push_str(rng.pick(REFS));
    }
    r
}

/// The URL invariants; `Err` names the broken one.
fn check_url(url: &Url) -> Result<(), String> {
    let text = url.to_text();
    if !text.starts_with(url.scheme()) || text.as_bytes().get(url.scheme().len()) != Some(&b':') {
        return Err(format!("scheme not kept: {}", text));
    }
    if text.len() > MAX_URL {
        return Err(format!("url longer than MAX_URL: {}", text.len()));
    }
    if Url::parse(&text).as_ref() != Ok(url) {
        return Err(format!("url does not round-trip: {}", text));
    }
    let target = url.target();
    if !target.starts_with('/') || target.bytes().any(|b| b <= b' ' || b >= 0x7f) {
        return Err(format!("bad request target {:?}", target));
    }
    let req = request(url, 7);
    let lines: Vec<&[u8]> = req.split(|&b| b == b'\n').collect();
    // GET, Host, User-Agent, Accept-Encoding, Range, Connection, empty line, "".
    if lines.len() != 8 || lines.iter().take(7).any(|l| l.last() != Some(&b'\r') || l[..l.len() - 1].contains(&b'\r')) {
        return Err(format!("request lines broken for {}", text));
    }
    if lines[0].iter().filter(|&&b| b == b' ').count() != 2 {
        return Err(format!("space injected into the request line for {}", text));
    }
    Ok(())
}

pub(super) fn urls(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let plain = Url::parse("http://base.example/a/b/c?q").map_err(|e| format!("base: {:?}", e))?;
    let secure = Url::parse("https://base.example/a/b/c?q").map_err(|e| format!("base: {:?}", e))?;
    for i in 0..count {
        let mut input = gen_url(rng).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        if i % 97 == 0 {
            input.resize(MAX_URL + rng.below(64), b'a');
        }
        let text = String::from_utf8_lossy(&input);
        let first = Url::parse(&text);
        if first != Url::parse(&text) {
            return Err(format!("url nondeterministic: {}", hex(&input)));
        }
        if let Ok(url) = &first {
            *accepted += 1;
            check_url(url).map_err(|e| format!("{} (input {})", e, hex(&input)))?;
        }
        let mut reference = gen_reference(rng).into_bytes();
        if i % 2 == 0 {
            mutate(rng, &mut reference);
        }
        let reference = String::from_utf8_lossy(&reference);
        // Stage 8 #13 part 5: half the references are resolved against an https base.
        let base = if i % 2 == 0 { &plain } else { &secure };
        if let Ok(joined) = base.join(&reference) {
            check_url(&joined).map_err(|e| format!("join {:?}: {}", reference, e))?;
        }
    }
    Ok(())
}

/// A response from the grammar and the body a correct parser must deliver
/// (`None` when the generated framing is itself invalid or ends early).
/// Decimal numbers at the edges of 64 bits, often: 0, 1, 2^63-1, 2^63, 2^64-2,
/// 2^64-1, 2^64, 20 and more digits, leading zeros; otherwise a random value.
fn boundary_decimal(rng: &mut Rng) -> String {
    const EDGES: &[&str] = &[
        "0", "1", "2", "9223372036854775807", "9223372036854775808", "18446744073709551614",
        "18446744073709551615", "18446744073709551616", "99999999999999999999",
        "0000000000000000000000000000001", "00018446744073709551615", "340282366920938463463374607431768211456",
    ];
    if rng.chance(70) {
        String::from(*rng.pick(EDGES))
    } else {
        format!("{}", rng.next() >> rng.below(64))
    }
}

/// The same for hexadecimal chunk sizes.
fn boundary_hex(rng: &mut Rng) -> String {
    const EDGES: &[&str] = &[
        "0", "1", "7fffffffffffffff", "8000000000000000", "fffffffffffffffe", "ffffffffffffffff",
        "FFFFFFFFFFFFFFFF", "10000000000000000", "00000000000000000000001", "0000000000000000ffffffffffffffff",
    ];
    if rng.chance(70) {
        String::from(*rng.pick(EDGES))
    } else {
        format!("{:x}", rng.next() >> rng.below(64))
    }
}

/// A decimal string's value, saturating at u128::MAX; None if not 1+ digits.
fn big(text: &str) -> Option<u128> {
    if text.is_empty() || !text.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    Some(text.bytes().fold(0u128, |v, b| v.saturating_mul(10).saturating_add(u128::from(b - b'0'))))
}

/// What `parse_content_range` must return, computed independently in 128 bits: the
/// numbers must fit in 64 bits, `first <= last`, the exclusive end `last + 1` must be
/// representable, and a known complete length must exceed `last`.
fn content_range_oracle(text: &str) -> Option<ContentRange> {
    const LIMIT: u128 = 1 << 64;
    let (unit, rest) = text.split_once(' ')?;
    if !unit.eq_ignore_ascii_case("bytes") {
        return None;
    }
    let (range, complete) = rest.split_once('/')?;
    if range == "*" {
        let c = big(complete)?;
        return (c < LIMIT).then_some(ContentRange::Unsatisfied { complete: c as u64 });
    }
    let (first, last) = range.split_once('-')?;
    let (first, last) = (big(first)?, big(last)?);
    let complete = if complete == "*" { None } else { Some(big(complete)?) };
    let ok = first <= last && last < LIMIT - 1 && complete.is_none_or(|c| c < LIMIT && last < c);
    ok.then(|| ContentRange::Range { first: first as u64, last: last as u64, complete: complete.map(|c| c as u64) })
}

fn gen_content_range(rng: &mut Rng) -> Vec<u8> {
    let unit = *rng.pick(&["bytes", "bytes", "BYTES", "items", ""]);
    let mut text = if rng.chance(15) {
        format!("{} */{}", unit, boundary_decimal(rng))
    } else {
        let complete = if rng.chance(30) { String::from("*") } else { boundary_decimal(rng) };
        format!("{} {}-{}/{}", unit, boundary_decimal(rng), boundary_decimal(rng), complete)
    }
    .into_bytes();
    if rng.chance(20) {
        mutate(rng, &mut text);
    }
    text
}

/// Checks `parse_content_range` against the oracle, and that every range it accepts
/// gives a representable exclusive end and length (what `Transfer` computes).
fn check_content_range(input: &[u8]) -> Result<(), String> {
    let got = parse_content_range(input);
    let expected = core::str::from_utf8(input).ok().and_then(content_range_oracle);
    if got != expected {
        return Err(format!("Content-Range {:?}: got {:?}, oracle {:?}", String::from_utf8_lossy(input), got, expected));
    }
    if let Some(ContentRange::Range { first, last, .. }) = got {
        let end = last.checked_add(1);
        if end.and_then(|e| e.checked_sub(first)).is_none() {
            return Err(format!("Content-Range {:?}: end or length not representable", String::from_utf8_lossy(input)));
        }
    }
    Ok(())
}

fn gen_response(rng: &mut Rng) -> (Vec<u8>, Option<Vec<u8>>, bool) {
    let body: Vec<u8> = (0..rng.below(300)).map(|_| rng.below(256) as u8).collect();
    let status = *rng.pick(&[200u16, 206, 301, 404, 500, 204, 304, 100]);
    let mut out = Vec::new();
    let mut valid = true;
    if status == 100 {
        out.extend_from_slice(b"HTTP/1.1 100 Continue\r\n\r\n");
    }
    let status = if status == 100 { 200 } else { status };
    let minor = if rng.chance(10) { 0 } else { 1 };
    out.extend_from_slice(format!("HTTP/1.{} {} Reason\r\n", minor, status).as_bytes());
    for _ in 0..rng.below(4) {
        out.extend_from_slice(rng.pick(&[&b"Server: x\r\n"[..], b"Location: /y\r\n", b"X-A:\tb \r\n", b"Date: today\r\n"]));
    }
    if status == 206 || rng.chance(10) {
        out.extend_from_slice(b"Content-Range: ");
        out.extend_from_slice(&gen_content_range(rng));
        out.extend_from_slice(b"\r\n");
    }
    // Boundary numbers in the framing fields (the declared length then no longer
    // matches the body, so the result is only checked for its invariants).
    let edge = rng.chance(30);
    let no_body = status == 204 || status == 304;
    let framing = rng.below(3);
    let mut eof = false;
    match framing {
        0 => {
            if edge {
                out.extend_from_slice(format!("Content-Length: {}\r\n\r\n", boundary_decimal(rng)).as_bytes());
                valid = false;
            } else {
                out.extend_from_slice(format!("Content-Length: {}\r\n\r\n", body.len()).as_bytes());
            }
            if !no_body {
                out.extend_from_slice(&body);
            }
        }
        1 if minor == 1 => {
            out.extend_from_slice(b"Transfer-Encoding: chunked\r\n\r\n");
            if !no_body {
                let mut rest = &body[..];
                while !rest.is_empty() {
                    let n = (1 + rng.below(64)).min(rest.len());
                    let ext = if rng.chance(20) { ";a=b" } else { "" };
                    if edge && rng.chance(30) {
                        out.extend_from_slice(format!("{}{}\r\n", boundary_hex(rng), ext).as_bytes());
                        valid = false;
                    } else {
                        out.extend_from_slice(format!("{:x}{}\r\n", n, ext).as_bytes());
                    }
                    out.extend_from_slice(&rest[..n]);
                    out.extend_from_slice(b"\r\n");
                    rest = &rest[n..];
                }
                out.extend_from_slice(b"0\r\n");
                if rng.chance(20) {
                    out.extend_from_slice(b"Trailer-Field: v\r\n");
                }
                out.extend_from_slice(b"\r\n");
            }
        }
        _ => {
            out.extend_from_slice(b"\r\n");
            if !no_body {
                out.extend_from_slice(&body);
                eof = true;
            }
        }
    }
    if rng.chance(10) {
        out.truncate(rng.below(out.len() + 1));
        valid = false;
    }
    let expected = if no_body { Vec::new() } else { body };
    (out, if valid { Some(expected) } else { None }, eof || rng.chance(50))
}

pub(super) fn responses(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        check_content_range(&gen_content_range(rng))?;
        let (mut input, mut expected, eof) = gen_response(rng);
        if i % 2 == 1 {
            mutate(rng, &mut input);
            expected = None;
        }
        if i % 211 == 0 {
            // Far beyond the head bound, with no end of head.
            input = Vec::from(&b"HTTP/1.1 200 OK\r\nX: "[..]);
            input.resize(4 * MAX_HEAD + rng.below(1000), b'a');
            expected = None;
        }
        let a = whole(&input, eof);
        let b = if i % 4 == 0 { bytewise(&input, eof) } else { drive(&input, &mut || 1 + rng.below(40), eof) };
        if a != b {
            return Err(format!("pieces change the result: {:?} vs {:?} for {}", a, b, hex(&input)));
        }
        if i % 211 == 0 && a != Err(ParseError::HeadTooLarge) {
            return Err(format!("oversized head gave {:?}", a));
        }
        let Ok(parsed) = a else { continue };
        *accepted += 1;
        if parsed.consumed > input.len() || parsed.body.len() > input.len() {
            return Err(format!("more output than input: {}", hex(&input)));
        }
        if let (Some(Framing::Length(n)), true) = (parsed.framing, parsed.done) {
            if parsed.body.len() as u64 != n {
                return Err(format!("Content-Length {} but body {}: {}", n, parsed.body.len(), hex(&input)));
            }
        }
        if let Some(body) = expected {
            if !parsed.done || parsed.body != body {
                return Err(format!("generated response misparsed: {:?} for {}", parsed, hex(&input)));
            }
        }
    }
    Ok(())
}
