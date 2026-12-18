//! Stage 8 #10 (D-092): hand-made cases for URLs, request bytes, the HTTP response
//! parser and Content-Range. Every malformed input must give its defined error, the
//! same whether it arrives whole or one byte at a time.
use super::http_fixture::{bytewise, whole, Parsed};
use super::Checks;
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use spam::http::{request, Error, Limits};
use spam::http_response::{
    parse_content_range, ContentRange, Framing, ParseError as P, MAX_CHUNK_LINE, MAX_FIELDS, MAX_HEAD,
    MAX_INTERIM, MAX_TRAILER, MAX_TRAILER_FIELDS,
};
use spam::url::{Url, UrlError as U, MAX_URL};

pub(super) fn run(c: &mut Checks) {
    url_cases(c);
    join_cases(c);
    child_cases(c);
    request_cases(c);
    response_cases(c);
    malformed_cases(c);
    content_range_cases(c);
    limits_cases(c);
}

fn url_cases(c: &mut Checks) {
    let good: &[(&str, &str, &str, u16, &str)] = &[
        ("http://example.com", "http://example.com/", "example.com", 80, "/"),
        ("HTTP://Example.COM:8080/a/b?x=1#frag", "http://example.com:8080/a/b?x=1", "example.com", 8080, "/a/b?x=1"),
        ("http://127.0.0.1:80/x", "http://127.0.0.1/x", "127.0.0.1", 80, "/x"),
        ("http://[::1]:8080/p", "http://[::1]:8080/p", "::1", 8080, "/p"),
        ("http://[FE80::1]/", "http://[fe80::1]/", "fe80::1", 80, "/"),
        ("http://h/a/./b/../c", "http://h/a/c", "h", 80, "/a/c"),
        ("http://h/a/b/..", "http://h/a/", "h", 80, "/a/"),
        ("http://h/../../x", "http://h/x", "h", 80, "/x"),
        ("http://h/%7Euser/~x_y-z.%41", "http://h/%7Euser/~x_y-z.%41", "h", 80, "/%7Euser/~x_y-z.%41"),
        ("http://h/a?b?c/d", "http://h/a?b?c/d", "h", 80, "/a?b?c/d"),
        ("http://h?q", "http://h/?q", "h", 80, "/?q"),
        ("http://h:65535/", "http://h:65535/", "h", 65535, "/"),
        ("http://h/!$&'()*+,;=:@", "http://h/!$&'()*+,;=:@", "h", 80, "/!$&'()*+,;=:@"),
        ("http://a-b.c0.example/", "http://a-b.c0.example/", "a-b.c0.example", 80, "/"),
        // An empty port means the default (RFC 3986 §3.2.3).
        ("http://h:/x", "http://h/x", "h", 80, "/x"),
        ("http://[::1]:/", "http://[::1]/", "::1", 80, "/"),
        // Stage 8 #13 part 5 (D-119): https:// with its default port 443.
        ("https://h", "https://h/", "h", 443, "/"),
        ("HTTPS://Mirror.Example:443/x", "https://mirror.example/x", "mirror.example", 443, "/x"),
        ("hTtPs://h:80/", "https://h:80/", "h", 80, "/"),
        ("http://h:443/", "http://h:443/", "h", 443, "/"),
        ("https://h:/x", "https://h/x", "h", 443, "/x"),
        ("https://[::1]:8443/p", "https://[::1]:8443/p", "::1", 8443, "/p"),
        ("https://192.0.2.1/", "https://192.0.2.1/", "192.0.2.1", 443, "/"),
    ];
    for (text, normal, host, port, target) in good {
        match Url::parse(text) {
            Ok(url) => {
                let ok = url.to_text() == *normal && url.host() == *host && url.port() == *port && url.target() == *target;
                c.check(ok, &format!("url: {} -> {} ({} {} {})", text, url, url.host(), url.port(), url.target()));
            }
            Err(e) => c.check(false, &format!("url: {} rejected: {:?}", text, e)),
        }
    }
    let label64 = format!("http://{}.com/", "a".repeat(64));
    let host254 = format!("http://{}a/", "abcdefghi.".repeat(25) + &"b".repeat(3));
    let long = format!("http://h/{}", "a".repeat(MAX_URL));
    let bad: &[(&str, U)] = &[
        ("httpss://h/", U::UnsupportedScheme),
        ("http+s://h/", U::UnsupportedScheme),
        ("https:/x", U::MissingAuthority),
        ("https://user@h/", U::Userinfo),
        ("https://a.com./", U::BadHost),
        ("https://a_b.com/", U::BadHost),
        ("https://h:0/", U::BadPort),
        ("ftp://h/", U::UnsupportedScheme),
        ("file:///x", U::UnsupportedScheme),
        ("h/x", U::NotAbsolute),
        ("", U::NotAbsolute),
        ("//h/x", U::NotAbsolute),
        ("http:/x", U::MissingAuthority),
        ("http:x", U::MissingAuthority),
        ("http://user@h/", U::Userinfo),
        ("http://user:pw@h/", U::Userinfo),
        ("http:///x", U::BadHost),
        ("http://-a.com/", U::BadHost),
        ("http://a-.com/", U::BadHost),
        ("http://a..com/", U::BadHost),
        ("http://a.com./", U::BadHost),
        ("http://a_b.com/", U::BadHost),
        ("http://h%41/", U::BadHost),
        ("http://[v1.x]/", U::BadHost),
        ("http://[::1/", U::BadHost),
        ("http://[::1]x/", U::BadHost),
        ("http://[1]/", U::BadHost),
        ("http://h:0/", U::BadPort),
        ("http://h:65536/", U::BadPort),
        ("http://h:+80/", U::BadPort),
        ("http://h:123456/", U::BadPort),
        ("http://h:8a/", U::BadPort),
        ("http://h/a b", U::BadCharacter),
        ("http://h/%zz", U::BadCharacter),
        ("http://h/%4", U::BadCharacter),
        ("http://h/\u{e9}", U::BadCharacter),
        ("http://h/a#b#c", U::BadCharacter),
        ("http://h/<x>", U::BadCharacter),
        ("http://h/a\\b", U::BadCharacter),
        ("http://h/?a|b", U::BadCharacter),
        ("http://h/\t", U::BadCharacter),
        (&label64, U::BadHost),
        (&host254, U::BadHost),
        (&long, U::TooLong),
    ];
    for (text, error) in bad {
        let got = Url::parse(text).err();
        c.check(got == Some(*error), &format!("url: {:?} rejected as {:?}: got {:?}", text.get(..60).unwrap_or(text), error, got));
    }
    c.check(
        U::UnsupportedScheme.text() == "unsupported URL scheme (only http:// and https:// are supported)",
        "url: scheme error text",
    );
    let schemes = ["http://h/", "https://h/", "HTTPS://h/"].map(|t| Url::parse(t).map(|u| (u.is_https(), u.scheme())));
    c.check(
        schemes == [Ok((false, "http")), Ok((true, "https")), Ok((true, "https"))],
        &format!("url: is_https and scheme: {:?}", schemes),
    );
    // 253 characters is the longest name.
    let host253 = format!("http://{}{}/", "abcdefghi.".repeat(25), "abc");
    c.check(Url::parse(&host253).is_ok(), "url: a 253-character host name");
}

fn join_cases(c: &mut Checks) {
    // RFC 3986 §5.4 examples (http base, fragments dropped).
    let Ok(base) = Url::parse("http://a.example/b/c/d;p?q") else {
        c.check(false, "join: base parses");
        return;
    };
    let cases: &[(&str, &str)] = &[
        ("g", "http://a.example/b/c/g"),
        ("./g", "http://a.example/b/c/g"),
        ("g/", "http://a.example/b/c/g/"),
        ("/g", "http://a.example/g"),
        ("//g", "http://g/"),
        ("//g:81/x?y", "http://g:81/x?y"),
        ("?y", "http://a.example/b/c/d;p?y"),
        ("g?y", "http://a.example/b/c/g?y"),
        ("#s", "http://a.example/b/c/d;p?q"),
        ("g#s", "http://a.example/b/c/g"),
        ("", "http://a.example/b/c/d;p?q"),
        (".", "http://a.example/b/c/"),
        ("./", "http://a.example/b/c/"),
        ("..", "http://a.example/b/"),
        ("../", "http://a.example/b/"),
        ("../g", "http://a.example/b/g"),
        ("../..", "http://a.example/"),
        ("../../g", "http://a.example/g"),
        ("../../../g", "http://a.example/g"),
        ("/./g", "http://a.example/g"),
        ("/../g", "http://a.example/g"),
        ("g.", "http://a.example/b/c/g."),
        (".g", "http://a.example/b/c/.g"),
        ("g/../h", "http://a.example/b/c/h"),
        ("g;x=1/../y", "http://a.example/b/c/y"),
        ("http://other.example:81/x", "http://other.example:81/x"),
        ("HTTP://Other.Example/", "http://other.example/"),
        // D-119: an https:// target parses (the transfer decides whether to follow).
        ("https://x/", "https://x/"),
        ("HTTPS://X:443/y", "https://x/y"),
    ];
    for (reference, expected) in cases {
        let got = base.join(reference).map(|u| u.to_text());
        c.check(got.as_deref() == Ok(*expected), &format!("join: {:?} -> {:?}", reference, got));
    }
    // A network-path reference keeps the base's scheme (RFC 3986 §5.2.2), and so its
    // default port.
    let Ok(secure) = Url::parse("https://a.example/b/c") else {
        c.check(false, "join: https base parses");
        return;
    };
    let secure_cases: &[(&str, &str)] = &[
        ("//g/x", "https://g/x"),
        ("//g:443/x", "https://g/x"),
        ("//g:80/x", "https://g:80/x"),
        ("../d", "https://a.example/d"),
        ("http://g/", "http://g/"),
    ];
    for (reference, expected) in secure_cases {
        let got = secure.join(reference).map(|u| u.to_text());
        c.check(got.as_deref() == Ok(*expected), &format!("join from https: {:?} -> {:?}", reference, got));
    }
    let bad: &[(&str, U)] = &[
        ("ftp://x/", U::UnsupportedScheme),
        ("g h", U::BadCharacter),
        ("//user@x/", U::Userinfo),
        ("//x:0/", U::BadPort),
        ("//", U::BadHost),
        ("%", U::BadCharacter),
    ];
    for (reference, error) in bad {
        let got = base.join(reference).err();
        c.check(got == Some(*error), &format!("join: {:?} rejected as {:?}: got {:?}", reference, error, got));
    }
    let long = "a".repeat(MAX_URL);
    c.check(base.join(&long).err() == Some(U::TooLong), "join: result too long");
}

fn child_cases(c: &mut Checks) {
    let (Ok(base), Ok(slash)) = (Url::parse("http://m.example/repo"), Url::parse("http://m.example/repo/?x")) else {
        c.check(false, "child: bases parse");
        return;
    };
    let got = base.child("pkgs/a-1.0.slpkg").map(|u| u.to_text());
    c.check(got.as_deref() == Ok("http://m.example/repo/pkgs/a-1.0.slpkg"), "child: below a path");
    let got = slash.child("f").map(|u| u.to_text());
    c.check(got.as_deref() == Ok("http://m.example/repo/f"), "child: query dropped, one slash");
    for bad in ["", "/abs", "a//b", "../x", "./x", "a/..", "a?b", "a#b", "a b", "a/"] {
        c.check(base.child(bad).err() == Some(U::BadSegment), &format!("child: {:?} refused", bad));
    }
}

fn request_cases(c: &mut Checks) {
    let Ok(url) = Url::parse("http://Example.com/p/a%20b?q=1#f") else {
        c.check(false, "request: URL parses");
        return;
    };
    let expected = "GET /p/a%20b?q=1 HTTP/1.1\r\nHost: example.com\r\nUser-Agent: spam\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
    let got = request(&url, 0);
    c.check(got == expected.as_bytes(), &format!("request: plain GET: {:?}", String::from_utf8_lossy(&got)));
    if let Ok(url) = Url::parse("http://[::1]:8080/") {
        let expected = "GET / HTTP/1.1\r\nHost: [::1]:8080\r\nUser-Agent: spam\r\nAccept-Encoding: identity\r\nRange: bytes=1234-\r\nConnection: close\r\n\r\n";
        let got = request(&url, 1234);
        c.check(got == expected.as_bytes(), &format!("request: range, IPv6 host: {:?}", String::from_utf8_lossy(&got)));
    } else {
        c.check(false, "request: IPv6 URL parses");
    }
}

/// Parses whole and byte by byte; both must give the same result.
fn parse(c: &mut Checks, what: &str, input: &[u8], eof: bool) -> Result<Parsed, P> {
    let a = whole(input, eof);
    let b = bytewise(input, eof);
    c.check(a == b, &format!("response: {}: whole {:?} vs bytewise {:?}", what, a, b));
    a
}

/// Name, input, end of stream, status, framing, body, bytes consumed.
type Good<'a> = (&'a str, &'a [u8], bool, u16, Framing, &'a [u8], usize);

fn response_cases(c: &mut Checks) {
    let ok: &[Good<'_>] = &[
        ("content-length", b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhelloEXTRA", false, 200, Framing::Length(5), b"hello", 43),
        (
            "chunked with extensions and trailer",
            b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6 ; name = val;q=\"a \\\"b\"\r\n world\r\n000\r\nX-T: 1\r\n\r\nZ",
            false, 200, Framing::Chunked, b"hello world", 106,
        ),
        ("upper-case hex", b"HTTP/1.1 200 OK\r\ntransfer-encoding:Chunked\r\n\r\nA\r\n0123456789\r\n0\r\n\r\n", false, 200, Framing::Chunked, b"0123456789", 66),
        ("close-delimited", b"HTTP/1.0 200 OK\r\n\r\nabc", true, 200, Framing::Close, b"abc", 22),
        ("204 has no body", b"HTTP/1.1 204 No Content\r\nContent-Length: 7\r\n\r\n", false, 204, Framing::None, b"", 46),
        ("304 has no body", b"HTTP/1.1 304 Not Modified\r\nContent-Length: 10\r\n\r\n", false, 304, Framing::None, b"", 49),
        ("interim responses", b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early\r\nLink: x\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", false, 200, Framing::Length(2), b"ok", 96),
        ("no reason phrase", b"HTTP/1.1 404\r\nContent-Length: 0\r\n\r\n", false, 404, Framing::Length(0), b"", 35),
        ("empty reason phrase", b"HTTP/1.1 500 \r\ncontent-LENGTH:  3 \r\nX-Empty:\r\n\r\nerr", false, 500, Framing::Length(3), b"err", 51),
        ("later minor version", b"HTTP/1.7 200 OK\r\nContent-Length: 1\r\n\r\nx", false, 200, Framing::Length(1), b"x", 39),
        ("obs-text in values", b"HTTP/1.1 200 \xe9t\xe9\r\nX: \xff\tv\r\nContent-Length: 0\r\n\r\n", false, 200, Framing::Length(0), b"", 47),
        ("zero-length close body", b"HTTP/1.1 200 OK\r\n\r\n", true, 200, Framing::Close, b"", 19),
        // RFC 9110 §5.6.1.2: empty list elements are ignored.
        ("empty coding elements", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: ,chunked, ,\r\n\r\n1\r\nz\r\n0\r\n\r\n", false, 200, Framing::Chunked, b"z", 62),
        // 1*DIGIT and 1*HEXDIG allow any number of leading zeros.
        ("long zero-padded length", b"HTTP/1.1 200 OK\r\nContent-Length: 0000000000000000000000003\r\n\r\nabc", false, 200, Framing::Length(3), b"abc", 65),
        ("long zero-padded chunk size", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n00000000000000000000002\r\nab\r\n0\r\n\r\n", false, 200, Framing::Chunked, b"ab", 81),
    ];
    for (what, input, eof, status, framing, body, consumed) in ok {
        match parse(c, what, input, *eof) {
            Ok(p) => c.check(
                p.status == Some(*status) && p.framing == Some(*framing) && p.body == *body && p.done && p.consumed == *consumed,
                &format!("response: {}: {:?}", what, p),
            ),
            Err(e) => c.check(false, &format!("response: {}: error {:?}", what, e)),
        }
    }
    // Exactly MAX_INTERIM interim responses are skipped; one more is refused.
    let mut input = Vec::new();
    for _ in 0..MAX_INTERIM {
        input.extend_from_slice(b"HTTP/1.1 100 Continue\r\n\r\n");
    }
    let mut more = input.clone();
    input.extend_from_slice(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
    let r = parse(c, "interim limit", &input, false);
    c.check(r.is_ok_and(|p| p.done), "response: MAX_INTERIM interim responses");
    more.extend_from_slice(b"HTTP/1.1 100 Continue\r\n\r\n");
    let r = parse(c, "interim + 1", &more, false);
    c.check(r == Err(P::TooManyInterim), "response: one interim too many");
    // MAX_FIELDS fields parse; one more does not. A head of exactly MAX_HEAD bytes parses.
    let fields = |n: usize| {
        let mut h = Vec::from(&b"HTTP/1.1 200 OK\r\n"[..]);
        for i in 0..n {
            h.extend_from_slice(format!("X-{}: v\r\n", i).as_bytes());
        }
        h.extend_from_slice(b"\r\n");
        h
    };
    let r = parse(c, "MAX_FIELDS", &fields(MAX_FIELDS), true);
    c.check(r.is_ok_and(|p| p.done), "response: MAX_FIELDS fields");
    let r = parse(c, "MAX_FIELDS + 1", &fields(MAX_FIELDS + 1), true);
    c.check(r == Err(P::TooManyFields), "response: too many fields");
    let sized = |len: usize| {
        let mut h = Vec::from(&b"HTTP/1.1 200 OK\r\nX: "[..]);
        h.resize(len - 4, b'a');
        h.extend_from_slice(b"\r\n\r\n");
        h
    };
    let r = parse(c, "MAX_HEAD", &sized(MAX_HEAD), true);
    c.check(r.is_ok_and(|p| p.done), "response: head of MAX_HEAD bytes");
    let r = parse(c, "MAX_HEAD + 1", &sized(MAX_HEAD + 1), true);
    c.check(r == Err(P::HeadTooLarge), "response: head too large");
    // A chunk line of MAX_CHUNK_LINE bytes parses; one more byte is refused.
    let chunk_line = |len: usize| {
        let mut b = Vec::from(&b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1;x="[..]);
        let start = b.len() - 4;
        b.resize(start + len, b'v');
        b.extend_from_slice(b"\r\nz\r\n0\r\n\r\n");
        b
    };
    let r = parse(c, "chunk line", &chunk_line(MAX_CHUNK_LINE), false);
    c.check(r.is_ok_and(|p| p.body == b"z"), "response: longest chunk line");
    let r = parse(c, "chunk line + 1", &chunk_line(MAX_CHUNK_LINE + 1), false);
    c.check(r == Err(P::ChunkLineTooLong), "response: chunk line too long");
    // Trailer bounds.
    let trailer = |fields: usize, value: usize| {
        let mut b = Vec::from(&b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n"[..]);
        for i in 0..fields {
            b.extend_from_slice(format!("T{}: {}\r\n", i, "v".repeat(value)).as_bytes());
        }
        b.extend_from_slice(b"\r\n");
        b
    };
    let r = parse(c, "trailer fields", &trailer(MAX_TRAILER_FIELDS, 1), false);
    c.check(r.is_ok_and(|p| p.done), "response: MAX_TRAILER_FIELDS");
    let r = parse(c, "trailer fields + 1", &trailer(MAX_TRAILER_FIELDS + 1, 1), false);
    c.check(r == Err(P::TrailerTooLarge), "response: too many trailer fields");
    let r = parse(c, "trailer bytes", &trailer(1, MAX_TRAILER), false);
    c.check(r == Err(P::TrailerTooLarge), "response: trailer too large");
}

fn malformed_cases(c: &mut Checks) {
    const CL: &str = "HTTP/1.1 200 OK\r\nContent-Length: ";
    const TE: &str = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    let owned: Vec<(String, Vec<u8>, bool, P)> = Vec::from([
        ("17 hex digits".into(), format!("{}{}\r\n", TE, "1".repeat(17)).into_bytes(), false, P::BadChunkSize),
        ("length above 2^64".into(), format!("{}{}\r\n\r\n", CL, "9".repeat(20)).into_bytes(), false, P::BadContentLength),
    ]);
    let cases: &[(&str, &[u8], bool, P)] = &[
        ("no response", b"", true, P::NoResponse),
        ("truncated head", b"HTTP/1.1 200 OK\r\nContent-Le", true, P::Truncated),
        ("truncated body", b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel", true, P::Truncated),
        ("truncated chunked body", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n", true, P::Truncated),
        ("truncated trailer", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nX: 1\r\n", true, P::Truncated),
        ("bare LF line ends", b"HTTP/1.1 200 OK\nContent-Length: 0\n\n", false, P::BadLineEnding),
        ("bare LF after a field", b"HTTP/1.1 200 OK\r\nX: 1\n\r\n", false, P::BadLineEnding),
        ("bare CR in a value", b"HTTP/1.1 200 OK\r\nX: a\rb\r\n\r\n", false, P::BadLineEnding),
        ("bare CR in the status line", b"HTTP/1.1 200 O\rK\r\n\r\n", false, P::BadLineEnding),
        ("HTTP/0.9 body", b"<html>\r\n\r\n", false, P::BadStatusLine),
        ("lower-case version", b"http/1.1 200 OK\r\n\r\n", false, P::BadStatusLine),
        ("HTTP/2", b"HTTP/2 200\r\n\r\n", false, P::BadStatusLine),
        ("HTTP/2.0", b"HTTP/2.0 200 OK\r\n\r\n", false, P::UnsupportedVersion),
        ("two-digit minor", b"HTTP/1.10 200 OK\r\n\r\n", false, P::BadStatusLine),
        ("two-digit status", b"HTTP/1.1 99 OK\r\n\r\n", false, P::BadStatusLine),
        ("four-digit status", b"HTTP/1.1 2000 OK\r\n\r\n", false, P::BadStatusLine),
        ("two spaces", b"HTTP/1.1  200 OK\r\n\r\n", false, P::BadStatusLine),
        ("control in reason", b"HTTP/1.1 200 O\x01K\r\n\r\n", false, P::BadStatusLine),
        ("status 600", b"HTTP/1.1 600 X\r\n\r\n", false, P::BadStatusCode),
        ("status 099", b"HTTP/1.1 099 X\r\n\r\n", false, P::BadStatusCode),
        ("101", b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: x\r\n\r\n", false, P::SwitchingProtocols),
        ("empty head", b"\r\n\r\n", false, P::BadStatusLine),
        ("obs-fold first", b"HTTP/1.1 200 OK\r\n X: folded\r\n\r\n", false, P::ObsFold),
        ("obs-fold continuation", b"HTTP/1.1 200 OK\r\nX: a\r\n\tb\r\n\r\n", false, P::ObsFold),
        ("missing colon", b"HTTP/1.1 200 OK\r\nNoColon\r\n\r\n", false, P::MissingColon),
        ("empty name", b"HTTP/1.1 200 OK\r\n: v\r\n\r\n", false, P::BadFieldName),
        ("space in name", b"HTTP/1.1 200 OK\r\nX Y: v\r\n\r\n", false, P::BadFieldName),
        ("non-token name", b"HTTP/1.1 200 OK\r\nX(Y): v\r\n\r\n", false, P::BadFieldName),
        ("space before colon", b"HTTP/1.1 200 OK\r\nContent-Length : 0\r\n\r\n", false, P::SpaceBeforeColon),
        ("tab before colon", b"HTTP/1.1 200 OK\r\nX\t: v\r\n\r\n", false, P::SpaceBeforeColon),
        ("NUL in value", b"HTTP/1.1 200 OK\r\nX: a\x00b\r\n\r\n", false, P::BadFieldValue),
        ("DEL in value", b"HTTP/1.1 200 OK\r\nX: \x7f\r\n\r\n", false, P::BadFieldValue),
        ("length not a number", b"HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\n", false, P::BadContentLength),
        ("negative length", b"HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n", false, P::BadContentLength),
        ("signed length", b"HTTP/1.1 200 OK\r\nContent-Length: +5\r\n\r\n", false, P::BadContentLength),
        ("empty length", b"HTTP/1.1 200 OK\r\nContent-Length:\r\n\r\n", false, P::BadContentLength),
        ("length list", b"HTTP/1.1 200 OK\r\nContent-Length: 5, 5\r\n\r\nhello", false, P::BadContentLength),
        ("duplicate equal lengths", b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 5\r\n\r\nhello", false, P::DuplicateContentLength),
        ("conflicting lengths", b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\ncontent-length: 6\r\n\r\nhello", false, P::DuplicateContentLength),
        ("length and chunked", b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", false, P::ContentLengthWithTransferEncoding),
        ("chunked and length", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n", false, P::ContentLengthWithTransferEncoding),
        ("gzip coding", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("gzip, chunked", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("chunked twice", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked, chunked\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("chunked in two fields", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("empty coding", b"HTTP/1.1 200 OK\r\nTransfer-Encoding:\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("only empty coding elements", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: , ,\r\n\r\n", false, P::UnsupportedTransferCoding),
        ("chunk size over 64 bits", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n00010000000000000000\r\n", false, P::BadChunkSize),
        ("length over 64 bits", b"HTTP/1.1 200 OK\r\nContent-Length: 0018446744073709551616\r\n\r\n", false, P::BadContentLength),
        ("chunked in HTTP/1.0", b"HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", false, P::TransferEncodingInHttp10),
        ("chunk size not hex", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\ng\r\n", false, P::BadChunkSize),
        ("empty chunk size", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\n", false, P::BadChunkSize),
        ("0x prefix", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0x5\r\n", false, P::BadChunkSize),
        ("space before size", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n 5\r\n", false, P::BadChunkSize),
        ("space after size", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5 \r\n", false, P::BadChunkExtension),
        ("empty extension", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;\r\n", false, P::BadChunkExtension),
        ("extension without name", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;=x\r\n", false, P::BadChunkExtension),
        ("extension without value", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;a=\r\n", false, P::BadChunkExtension),
        ("open quoted extension", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;a=\"x\r\n", false, P::BadChunkExtension),
        ("chunk line bare LF", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\nhello\r\n", false, P::BadLineEnding),
        ("chunk data too long", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhelloX\r\n0\r\n\r\n", false, P::BadChunkEnd),
        ("chunk data CR only", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\rX", false, P::BadChunkEnd),
        ("trailer obs-fold", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nA: 1\r\n b\r\n\r\n", false, P::ObsFold),
        ("trailer without colon", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nbad\r\n\r\n", false, P::MissingColon),
        ("trailer bare LF", b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\n", false, P::BadLineEnding),
    ];
    let all = cases.iter().map(|(w, i, e, p)| (*w, *i, *e, *p)).chain(owned.iter().map(|(w, i, e, p)| (w.as_str(), i.as_slice(), *e, *p)));
    for (what, input, eof, error) in all {
        let got = parse(c, what, input, eof);
        c.check(got.as_ref().err() == Some(&error), &format!("malformed: {}: expected {:?}, got {:?}", what, error, got));
        c.check(!error.text().is_empty(), "malformed: error text");
    }
}

fn content_range_cases(c: &mut Checks) {
    let good: &[(&[u8], ContentRange)] = &[
        (b"bytes 0-4/5", ContentRange::Range { first: 0, last: 4, complete: Some(5) }),
        (b"bytes 2-4/*", ContentRange::Range { first: 2, last: 4, complete: None }),
        (b"BYTES 0-0/1", ContentRange::Range { first: 0, last: 0, complete: Some(1) }),
        (b"bytes */5", ContentRange::Unsatisfied { complete: 5 }),
        (b"bytes 0-9999999999999999998/9999999999999999999", ContentRange::Range { first: 0, last: 9_999_999_999_999_999_998, complete: Some(9_999_999_999_999_999_999) }),
        // The largest range whose exclusive end (last + 1) is still a u64.
        (b"bytes 0-18446744073709551614/*", ContentRange::Range { first: 0, last: u64::MAX - 1, complete: None }),
        (b"bytes 1-18446744073709551614/18446744073709551615", ContentRange::Range { first: 1, last: u64::MAX - 1, complete: Some(u64::MAX) }),
        (b"bytes 000000000000000000000001-2/3", ContentRange::Range { first: 1, last: 2, complete: Some(3) }),
        (b"bytes */18446744073709551615", ContentRange::Unsatisfied { complete: u64::MAX }),
    ];
    for (text, expected) in good {
        let got = parse_content_range(text);
        c.check(got == Some(*expected), &format!("content-range: {:?}: {:?}", String::from_utf8_lossy(text), got));
    }
    for bad in [
        &b"bytes 5-4/10"[..], b"bytes 0-5/5", b"items 0-1/2", b"bytes 0-1", b"bytes -1/5", b"bytes  0-1/5",
        b"bytes 0-1/", b"bytes */*", b"bytes 1-/5", b"bytes", b"", b"bytes 0-1/5 ", b"bytes 0x1-2/3",
        b"bytes 0-1/99999999999999999999",
        // PR #111 review (P1): an inclusive last byte of u64::MAX has no representable
        // exclusive end; with an unknown total it used to abort the downloader.
        b"bytes 0-18446744073709551615/*", b"bytes 1-18446744073709551615/*",
        b"bytes 18446744073709551615-18446744073709551615/*",
        b"bytes 18446744073709551614-18446744073709551615/*",
        b"bytes 0-18446744073709551615/18446744073709551615", b"bytes 0-18446744073709551616/*",
        b"bytes 18446744073709551616-18446744073709551617/*", b"bytes */18446744073709551616",
        // first beyond the complete length; complete length below the range.
        b"bytes 10-12/10", b"bytes 1000-1999/500",
    ] {
        c.check(parse_content_range(bad).is_none(), &format!("content-range: {:?} refused", String::from_utf8_lossy(bad)));
    }
}

fn limits_cases(c: &mut Checks) {
    c.check(Limits::DEFAULT.validate().is_ok(), "limits: defaults valid");
    let zero = Limits { idle_ms: 0, ..Limits::DEFAULT };
    let huge = Limits { total_ms: spam::http::MAX_LIMIT_MS + 1, ..Limits::DEFAULT };
    c.check(matches!(zero.validate(), Err(Error::Invalid(_))), "limits: zero refused");
    c.check(matches!(huge.validate(), Err(Error::Invalid(_))), "limits: over the maximum refused");
    tls_error_cases(c);
    c.check(Error::Sink(5).is_final() && !Error::Status(404).is_final(), "error: final classes");
    c.check(Error::IdleTimeout.keeps_partial() && !Error::TooLarge.keeps_partial(), "error: partial classes");
    c.check(!Error::Mismatch.is_final() && !Error::Mismatch.keeps_partial(), "error: a mismatch fails only the mirror");
    // Finding B: only descriptor and memory exhaustion end the job; any other
    // socket() failure (no IPv6 in the kernel) fails that address only.
    use spam::net::socket_error_is_local;
    for (errno, local) in [(24, true), (23, true), (105, true), (12, true), (97, false), (93, false), (13, false), (22, false)] {
        c.check(socket_error_is_local(errno) == local, &format!("socket errno {}: local = {}", errno, local));
    }
}

/// Stage 8 #13 part 5 (D-119): the TLS errors' classes and codes, the Host field of
/// https:// requests, and the one decision about the end of a TLS connection.
fn tls_error_cases(c: &mut Checks) {
    use spam::http::{judge_tls_end, TlsEnd};
    use sloptls::{ErrorKind, Position, Reason, TlsError};
    let cert = |kind| TlsError::Certificate(sloptls::Error { kind, position: Position::Received(0) });
    let tls = |error| Error::Tls { error, handshake: true };
    let codes = [
        (Error::NoTrustAnchors, "no-trust-anchors"),
        (Error::Downgrade, "https-downgrade"),
        (Error::TlsName(ErrorKind::InvalidHostName), "tls-name"),
        (Error::HandshakeTimeout, "tls-handshake-timeout"),
        (tls(cert(ErrorKind::Expired)), "tls-certificate"),
        (Error::Tls { error: TlsError::Truncated, handshake: false }, "tls-truncated"),
        (tls(TlsError::Truncated), "tls"),
        (tls(TlsError::PeerAlert(70)), "tls"),
    ];
    for (error, code) in &codes {
        c.check(error.code() == *code, &format!("error: code of {:?} is {}", error, code));
    }
    // A failing random source stops the job. A refused certificate fails that mirror
    // only (owners' answer of 2026-12-07 to D-119 question 1), like every other TLS
    // failure, and it is never a cut that keeps bytes.
    c.check(!tls(cert(ErrorKind::HostNameMismatch)).is_final(), "error: a refused certificate fails the mirror only");
    c.check(!tls(cert(ErrorKind::Expired)).keeps_partial(), "error: a refused certificate keeps nothing");
    c.check(tls(TlsError::Random).is_final(), "error: a failing random source is final");
    c.check(!tls(TlsError::PeerAlert(70)).is_final(), "error: a TLS 1.2-only server fails the mirror");
    c.check(!tls(TlsError::Fatal(Reason::BadRecordMac)).is_final(), "error: a bad record fails the mirror");
    c.check(!Error::NoTrustAnchors.is_final() && !Error::Downgrade.is_final(), "error: redirect refusals fail the mirror");
    // Only a cut keeps the authenticated bytes for Range.
    c.check(Error::Tls { error: TlsError::Truncated, handshake: false }.keeps_partial(), "error: a TLS cut keeps the bytes");
    c.check(!tls(TlsError::Truncated).keeps_partial(), "error: a cut handshake keeps nothing");
    c.check(
        !Error::Tls { error: TlsError::Fatal(Reason::BadRecordMac), handshake: false }.keeps_partial(),
        "error: a bad record keeps nothing",
    );
    // The messages a user sees.
    let texts = [
        (tls(cert(ErrorKind::UnknownIssuer)), "unknown CA"),
        (tls(cert(ErrorKind::HostNameMismatch)), "does not match the host name"),
        (tls(cert(ErrorKind::Expired)), "has expired"),
        (tls(cert(ErrorKind::Sha1Signature)), "SHA-1"),
        (tls(cert(ErrorKind::RsaKeyTooSmall)), "under 2048 bits"),
        (tls(TlsError::PeerAlert(70)), "does not support TLS 1.3"),
        (tls(TlsError::Fatal(Reason::OldVersion)), "does not support TLS 1.3"),
        (tls(TlsError::PeerAlert(40)), "alert handshake_failure (40)"),
        (tls(TlsError::Truncated), "during the TLS handshake"),
        (Error::Tls { error: TlsError::Truncated, handshake: false }, "possible truncation"),
        (Error::NoTrustAnchors, "pass the CA file"),
        (Error::Downgrade, "from https:// to http://"),
    ];
    for (error, part) in &texts {
        let text = format!("{}", error);
        c.check(text.contains(part), &format!("error: text of {:?} mentions {:?}: {}", error, part, text));
    }
    // judge_tls_end, every row on both sides of "complete" (owners' answer 1).
    let truncated = Err(Error::Tls { error: TlsError::Truncated, handshake: false });
    let mac = TlsError::Fatal(Reason::BadRecordMac);
    let table: [(bool, TlsEnd, Result<(), Error>); 8] = [
        (false, TlsEnd::CloseNotify, Ok(())),
        (true, TlsEnd::CloseNotify, Ok(())),
        (false, TlsEnd::Truncated, truncated.clone()),
        (true, TlsEnd::Truncated, Ok(())),
        (false, TlsEnd::Reset(104), Err(Error::Io(104))),
        (true, TlsEnd::Reset(104), Ok(())),
        (false, TlsEnd::Failed(mac), Err(Error::Tls { error: mac, handshake: false })),
        // An authentication failure after a complete response still fails (D-119).
        (true, TlsEnd::Failed(mac), Err(Error::Tls { error: mac, handshake: false })),
    ];
    for (complete, end, expected) in &table {
        let got = judge_tls_end(*complete, *end);
        c.check(got == *expected, &format!("judge_tls_end(complete {}, {:?}) = {:?}", complete, end, got));
    }
    // The Host field leaves out the scheme's default port.
    let host_of = |text: &str| Url::parse(text).map(|u| u.authority());
    c.check(
        host_of("https://h:443/") == Ok(String::from("h"))
            && host_of("https://h:80/") == Ok(String::from("h:80"))
            && host_of("http://h:443/") == Ok(String::from("h:443")),
        "request: Host field for https:// ports",
    );
}
