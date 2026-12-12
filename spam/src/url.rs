//! `http://` and `https://` URLs for SPAM's HTTP client (Stage 8 #10, D-092; Stage 8
//! #13 part 5, D-119; RFC 3986, RFC 9110 §4.2 and §4.2.2).
//!
//! The `http` and `https` schemes are accepted (any letter case); every other scheme is
//! [`UrlError::UnsupportedScheme`]. The default port is 80 for `http` and 443 for
//! `https`. The parser is strict: a host is a DNS name of
//! letters, digits, hyphens and dots, a dotted IPv4 address or a bracketed IPv6
//! address; user information (`user@`) is refused; the path and query may hold only
//! the characters RFC 3986 allows there, with well-formed `%HH` escapes. A fragment
//! is checked and dropped (it is never sent). Dot segments are removed (§5.2.4).
//! [`Url::join`] resolves a `Location` reference against a base (§5.2.2).

use alloc::string::String;
use core::fmt;

/// The longest URL accepted, as text, in either direction.
pub const MAX_URL: usize = 4096;
/// The longest DNS name accepted (RFC 1035: 253 characters without the final dot).
pub const MAX_HOST: usize = 253;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum UrlError {
    /// Longer than [`MAX_URL`].
    TooLong,
    /// Empty, or no `scheme:` where an absolute URL is required.
    NotAbsolute,
    /// A scheme other than `http` or `https`.
    UnsupportedScheme,
    /// `http:` not followed by `//authority`.
    MissingAuthority,
    /// `user@host`: credentials in URLs are not supported.
    Userinfo,
    /// The host is empty, too long or not a valid name or address.
    BadHost,
    /// The port is not decimal, 0 or above 65535.
    BadPort,
    /// A character not allowed in a path, query or fragment, or a bad `%` escape.
    BadCharacter,
    /// [`Url::child`]: an empty, `.` or `..` segment, or one with `?` or `#`.
    BadSegment,
}

impl UrlError {
    /// A fixed English text.
    pub fn text(self) -> &'static str {
        match self {
            Self::TooLong => "URL too long",
            Self::NotAbsolute => "not an absolute URL",
            Self::UnsupportedScheme => "unsupported URL scheme (only http:// and https:// are supported)",
            Self::MissingAuthority => "URL has no host",
            Self::Userinfo => "user information in URLs is not supported",
            Self::BadHost => "invalid host in URL",
            Self::BadPort => "invalid port in URL",
            Self::BadCharacter => "invalid character or escape in URL",
            Self::BadSegment => "invalid relative path",
        }
    }
}

impl fmt::Display for UrlError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.text())
    }
}

/// A parsed `http://` or `https://` URL without a fragment. `path` always starts with
/// `/`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Url {
    /// `https://`: fetched over TLS (D-119).
    https: bool,
    host: String,
    ipv6: bool,
    port: u16,
    path: String,
    query: Option<String>,
}

/// The parts of a URI reference (RFC 3986 §4.1), before validation of the host.
struct Parts<'a> {
    scheme: Option<&'a str>,
    authority: Option<&'a str>,
    path: &'a str,
    query: Option<&'a str>,
}

fn split(text: &str) -> Parts<'_> {
    let rest = match text.find('#') {
        Some(at) => &text[..at],
        None => text,
    };
    let (rest, query) = match rest.find('?') {
        Some(at) => (&rest[..at], Some(&rest[at + 1..])),
        None => (rest, None),
    };
    // A scheme is letters first, then letters, digits, +, - and ., then ':' before
    // any '/' (RFC 3986 §3.1, §4.2).
    let mut scheme = None;
    let mut rest = rest;
    if let Some(colon) = rest.find(':') {
        let candidate = &rest[..colon];
        let mut bytes = candidate.bytes();
        let valid = bytes.next().is_some_and(|b| b.is_ascii_alphabetic())
            && bytes.all(|b| b.is_ascii_alphanumeric() || b == b'+' || b == b'-' || b == b'.');
        if valid {
            scheme = Some(candidate);
            rest = &rest[colon + 1..];
        }
    }
    let (authority, path) = match rest.strip_prefix("//") {
        Some(after) => match after.find('/') {
            Some(at) => (Some(&after[..at]), &after[at..]),
            None => (Some(after), ""),
        },
        None => (None, rest),
    };
    Parts { scheme, authority, path, query }
}

fn is_unreserved(b: u8) -> bool {
    b.is_ascii_alphanumeric() || matches!(b, b'-' | b'.' | b'_' | b'~')
}

fn is_sub_delim(b: u8) -> bool {
    matches!(b, b'!' | b'$' | b'&' | b'\'' | b'(' | b')' | b'*' | b'+' | b',' | b';' | b'=')
}

/// Checks `text` against pchar (plus `extra`) with well-formed `%HH` escapes.
fn check_chars(text: &str, extra: &[u8]) -> Result<(), UrlError> {
    let bytes = text.as_bytes();
    let mut i = 0;
    while i < bytes.len() {
        let b = bytes[i];
        if b == b'%' {
            let ok = bytes.get(i + 1).is_some_and(u8::is_ascii_hexdigit)
                && bytes.get(i + 2).is_some_and(u8::is_ascii_hexdigit);
            if !ok {
                return Err(UrlError::BadCharacter);
            }
            i += 3;
            continue;
        }
        if !(is_unreserved(b) || is_sub_delim(b) || b == b':' || b == b'@' || extra.contains(&b)) {
            return Err(UrlError::BadCharacter);
        }
        i += 1;
    }
    Ok(())
}

/// A DNS name or dotted IPv4 address: labels of 1 to 63 letters, digits and
/// hyphens, not starting or ending with a hyphen. Returns it in lower case.
fn check_name(host: &str) -> Result<String, UrlError> {
    if host.is_empty() || host.len() > MAX_HOST {
        return Err(UrlError::BadHost);
    }
    for label in host.split('.') {
        let ok = !label.is_empty()
            && label.len() <= 63
            && label.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-')
            && !label.starts_with('-')
            && !label.ends_with('-');
        if !ok {
            return Err(UrlError::BadHost);
        }
    }
    Ok(host.to_ascii_lowercase())
}

/// The text inside `[...]`: hex digits, colons and (for an embedded IPv4 part)
/// dots, with at least two colons. The resolver checks the exact form.
fn check_ipv6(inner: &str) -> Result<String, UrlError> {
    let colons = inner.bytes().filter(|&b| b == b':').count();
    let ok = (2..=45).contains(&inner.len())
        && colons >= 2
        && inner.bytes().all(|b| b.is_ascii_hexdigit() || b == b':' || b == b'.');
    if ok {
        Ok(inner.to_ascii_lowercase())
    } else {
        Err(UrlError::BadHost)
    }
}

/// The port after ':'; empty means the scheme's default (RFC 3986 §3.2.3).
fn parse_port(text: &str, default: u16) -> Result<u16, UrlError> {
    if text.is_empty() {
        return Ok(default);
    }
    if text.len() > 5 || !text.bytes().all(|b| b.is_ascii_digit()) {
        return Err(UrlError::BadPort);
    }
    match text.parse::<u32>() {
        Ok(port @ 1..=65535) => u16::try_from(port).map_err(|_| UrlError::BadPort),
        _ => Err(UrlError::BadPort),
    }
}

/// Removes `.` and `..` segments (RFC 3986 §5.2.4). The input starts with `/` or is
/// empty; the output starts with `/`.
fn remove_dot_segments(path: &str) -> String {
    let mut out: alloc::vec::Vec<&str> = alloc::vec::Vec::new();
    let segments: alloc::vec::Vec<&str> = path.split('/').skip(1).collect();
    let last = segments.len().saturating_sub(1);
    // A final `.` or `..` leaves the path ending in `/`.
    let mut trailing_slash = false;
    for (i, segment) in segments.iter().enumerate() {
        match *segment {
            "." => trailing_slash = i == last,
            ".." => {
                out.pop();
                trailing_slash = i == last;
            }
            s => {
                out.push(s);
                trailing_slash = false;
            }
        }
    }
    let mut result = String::new();
    for segment in &out {
        result.push('/');
        result.push_str(segment);
    }
    if trailing_slash || result.is_empty() {
        result.push('/');
    }
    result
}

impl Url {
    /// Parses an absolute `http://` or `https://` URL.
    pub fn parse(text: &str) -> Result<Url, UrlError> {
        if text.len() > MAX_URL {
            return Err(UrlError::TooLong);
        }
        let parts = split(text);
        if parts.scheme.is_none() {
            return Err(UrlError::NotAbsolute);
        }
        Self::from_parts(&parts, text)
    }

    /// Validates the parts of an absolute reference; `text` is the whole input.
    fn from_parts(parts: &Parts<'_>, text: &str) -> Result<Url, UrlError> {
        let scheme = parts.scheme.unwrap_or("");
        let https = scheme.eq_ignore_ascii_case("https");
        if !https && !scheme.eq_ignore_ascii_case("http") {
            return Err(UrlError::UnsupportedScheme);
        }
        let default_port = if https { 443 } else { 80 };
        let Some(authority) = parts.authority else {
            return Err(UrlError::MissingAuthority);
        };
        if authority.contains('@') {
            return Err(UrlError::Userinfo);
        }
        let (host, ipv6, port) = if let Some(inside) = authority.strip_prefix('[') {
            let Some(close) = inside.find(']') else {
                return Err(UrlError::BadHost);
            };
            let after = &inside[close + 1..];
            let port = match after {
                "" => default_port,
                _ => match after.strip_prefix(':') {
                    Some(p) => parse_port(p, default_port)?,
                    None => return Err(UrlError::BadHost),
                },
            };
            (check_ipv6(&inside[..close])?, true, port)
        } else {
            let (name, port) = match authority.rfind(':') {
                Some(at) => (&authority[..at], parse_port(&authority[at + 1..], default_port)?),
                None => (authority, default_port),
            };
            (check_name(name)?, false, port)
        };
        check_chars(parts.path, b"/")?;
        if let Some(query) = parts.query {
            check_chars(query, b"/?")?;
        }
        if let Some(at) = text.find('#') {
            check_chars(&text[at + 1..], b"/?")?;
        }
        let url = Url {
            https,
            host,
            ipv6,
            port,
            path: remove_dot_segments(parts.path),
            query: parts.query.map(String::from),
        };
        if url.to_text().len() > MAX_URL {
            return Err(UrlError::TooLong);
        }
        Ok(url)
    }

    /// Resolves a URI reference (a `Location` value) against this URL, RFC 3986
    /// §5.2.2: absolute, network-path (`//host/...`), path-absolute (`/...`),
    /// relative-path and query-only forms. A fragment is dropped.
    pub fn join(&self, reference: &str) -> Result<Url, UrlError> {
        if reference.len() > MAX_URL {
            return Err(UrlError::TooLong);
        }
        let parts = split(reference);
        if parts.scheme.is_some() {
            return Self::from_parts(&parts, reference);
        }
        // Validate the reference's own characters before merging.
        check_chars(parts.path, b"/")?;
        if let Some(query) = parts.query {
            check_chars(query, b"/?")?;
        }
        if let Some(at) = reference.find('#') {
            check_chars(&reference[at + 1..], b"/?")?;
        }
        if let Some(authority) = parts.authority {
            // A network-path reference keeps the base's scheme (§5.2.2).
            let mut absolute = String::from(self.scheme());
            absolute.push_str("://");
            absolute.push_str(authority);
            absolute.push_str(parts.path);
            if let Some(query) = parts.query {
                absolute.push('?');
                absolute.push_str(query);
            }
            return Url::parse(&absolute);
        }
        let mut url = self.clone();
        if parts.path.is_empty() {
            if let Some(query) = parts.query {
                url.query = Some(String::from(query));
            }
        } else {
            let merged = if parts.path.starts_with('/') {
                String::from(parts.path)
            } else {
                // Merge (§5.2.3): the base path up to its last '/', then the reference.
                let base = &self.path[..self.path.rfind('/').map_or(0, |at| at + 1)];
                let mut merged = String::from(base);
                merged.push_str(parts.path);
                merged
            };
            url.path = remove_dot_segments(&merged);
            url.query = parts.query.map(String::from);
        }
        if url.to_text().len() > MAX_URL {
            return Err(UrlError::TooLong);
        }
        Ok(url)
    }

    /// The URL of `relative` below this one, used to build a mirror's URL for a file:
    /// this URL's path is taken as a directory (a missing final `/` is added) and its
    /// query is dropped. `relative` is one or more `/`-separated segments; each must
    /// be non-empty, not `.` or `..`, and contain only path characters.
    pub fn child(&self, relative: &str) -> Result<Url, UrlError> {
        if relative.is_empty() || relative.len() > MAX_URL {
            return Err(UrlError::BadSegment);
        }
        for segment in relative.split('/') {
            if segment.is_empty() || segment == "." || segment == ".." {
                return Err(UrlError::BadSegment);
            }
            check_chars(segment, b"").map_err(|_| UrlError::BadSegment)?;
        }
        let mut url = self.clone();
        if !url.path.ends_with('/') {
            url.path.push('/');
        }
        url.path.push_str(relative);
        url.query = None;
        if url.to_text().len() > MAX_URL {
            return Err(UrlError::TooLong);
        }
        Ok(url)
    }

    /// Whether the URL is `https://` (fetched over TLS, D-119).
    pub fn is_https(&self) -> bool {
        self.https
    }

    /// `"https"` or `"http"`.
    pub fn scheme(&self) -> &'static str {
        if self.https {
            "https"
        } else {
            "http"
        }
    }

    fn default_port(&self) -> u16 {
        if self.https {
            443
        } else {
            80
        }
    }

    /// The host as it appears in the URL, without brackets for IPv6. A DNS name is in
    /// lower case and never ends with a dot (the parser refuses an empty label); this
    /// is the name TLS sends and verifies for an `https://` URL (D-119).
    pub fn host(&self) -> &str {
        &self.host
    }

    pub fn port(&self) -> u16 {
        self.port
    }

    /// The request target: path and `?query` (RFC 9112 §3.2.1, origin-form).
    pub fn target(&self) -> String {
        let mut target = self.path.clone();
        if let Some(query) = &self.query {
            target.push('?');
            target.push_str(query);
        }
        target
    }

    /// The `Host` field value: the host (bracketed if IPv6) and a port other than the
    /// scheme's default (80 or 443).
    pub fn authority(&self) -> String {
        let mut text = String::new();
        if self.ipv6 {
            text.push('[');
            text.push_str(&self.host);
            text.push(']');
        } else {
            text.push_str(&self.host);
        }
        if self.port != self.default_port() {
            text.push(':');
            let mut digits = [0u8; 5];
            let mut n = self.port;
            let mut len = 0;
            while n > 0 || len == 0 {
                digits[len] = b'0' + (n % 10) as u8;
                n /= 10;
                len += 1;
            }
            for &d in digits[..len].iter().rev() {
                text.push(char::from(d));
            }
        }
        text
    }

    /// The normalized URL text.
    pub fn to_text(&self) -> String {
        let mut text = String::from(self.scheme());
        text.push_str("://");
        text.push_str(&self.authority());
        text.push_str(&self.target());
        text
    }
}

impl fmt::Display for Url {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.to_text())
    }
}
