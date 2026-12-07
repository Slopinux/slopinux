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
use super::http_fixture::{bytewise, drive, whole};
use super::{hex, mutate, Rng};
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use spam::http::request;
use spam::http_response::{Framing, ParseError, MAX_HEAD};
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
    let no_body = status == 204 || status == 304;
    let framing = rng.below(3);
    let mut eof = false;
    match framing {
        0 => {
            out.extend_from_slice(format!("Content-Length: {}\r\n\r\n", body.len()).as_bytes());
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
                    out.extend_from_slice(format!("{:x}{}\r\n", n, ext).as_bytes());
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
