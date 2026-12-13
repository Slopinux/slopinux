//! Host names: the reference identifier the caller gives, and its match against the
//! server certificate's subjectAltName (RFC 9525 section 6, the owners' answer 1 of
//! 2026-12-07: subjectAltName only, never the Common Name; a wildcard only as the whole
//! leftmost label; IP-address hosts match iPAddress entries).
//!
//! [`ServerName::parse`] classifies the host string once (RFC 9525 7.4):
//! - `[...]` or any string with a colon: an IPv6 address in the text forms of RFC 4291
//!   section 2.2 (hex groups, one `::`, a dotted IPv4 tail); zone identifiers refused;
//! - a string whose last label is all digits: an IPv4 address in dotted-decimal form,
//!   four decimal numbers 0-255 without leading zeros; anything else ending in a
//!   numeric label (`1.2.3`, `01.2.3.4`, `example.123`) is refused;
//! - otherwise a DNS name of A-labels: labels of letters, digits and hyphens, 1 to 63
//!   bytes, not starting or ending with a hyphen, at most 253 bytes in all. Upper case
//!   is folded to lower case. Refused (D-115 O-13, confirmed by the owners): a trailing dot, an empty
//!   label, any byte outside the LDH set (U-labels, underscores, NUL).
//!
//! Matching (RFC 9525 6.3, 6.4): a DNS host is compared with dNSName entries only,
//! label by label, ASCII case-insensitively; an IP host with iPAddress entries only,
//! byte for byte (4 bytes for IPv4, 16 for IPv6; an IPv4-mapped IPv6 host is IPv6). A
//! dNSName entry with a wildcard matches only if `*` is the entire leftmost label, the
//! only `*`, and at least two labels follow it (D-115 O-13: `*.example` never
//! matches); it then stands for exactly one non-empty label. The certificate parser
//! already refused every entry that is not well formed (`extensions::general_name`:
//! dNSNames in the preferred name syntax, iPAddress entries of 4 or 16 bytes), so the
//! only entries matching passes over are well-formed ones that cannot match: other
//! forms, the other address family, and `*.example`. [`dns_matches`] keeps its own
//! syntax checks for presented names that do not come from a parsed certificate.

use crate::der::Reader;
use crate::error::ErrorKind;
use crate::extensions::{GN_DNS, GN_IP};
use crate::limits::{MAX_HOST_NAME, MAX_LABEL};

/// A host name as the caller's reference identifier. Holds no allocation: the DNS
/// variant is a fixed 254-byte buffer, made once per connection.
#[allow(clippy::large_enum_variant)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ServerName {
    /// A DNS name in lower case.
    Dns(DnsName),
    Ipv4([u8; 4]),
    Ipv6([u8; 16]),
}

/// A validated DNS name, lower case, at most 253 bytes.
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct DnsName {
    bytes: [u8; MAX_HOST_NAME],
    len: u8,
}

impl DnsName {
    pub fn as_bytes(&self) -> &[u8] {
        &self.bytes[..usize::from(self.len)]
    }
}

impl core::fmt::Debug for DnsName {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(core::str::from_utf8(self.as_bytes()).unwrap_or("?"))
    }
}

fn is_ldh(b: u8) -> bool {
    b.is_ascii_alphanumeric() || b == b'-'
}

/// A valid LDH label: 1-63 bytes of letters, digits and hyphens, no hyphen at either end.
fn valid_label(label: &[u8]) -> bool {
    !label.is_empty()
        && label.len() <= MAX_LABEL
        && label.iter().all(|&b| is_ldh(b))
        && label[0] != b'-'
        && label[label.len() - 1] != b'-'
}

fn parse_ipv4(text: &[u8]) -> Option<[u8; 4]> {
    let mut out = [0u8; 4];
    let mut parts = text.split(|&b| b == b'.');
    for slot in out.iter_mut() {
        let part = parts.next()?;
        if part.is_empty() || part.len() > 3 || !part.iter().all(u8::is_ascii_digit) {
            return None;
        }
        if part.len() > 1 && part[0] == b'0' {
            return None;
        }
        let value = part.iter().fold(0u32, |v, &d| v * 10 + u32::from(d - b'0'));
        *slot = u8::try_from(value).ok()?;
    }
    if parts.next().is_some() {
        return None;
    }
    Some(out)
}

fn hex_group(group: &[u8]) -> Option<u16> {
    if group.is_empty() || group.len() > 4 {
        return None;
    }
    let mut value = 0u16;
    for &b in group {
        let d = (b as char).to_digit(16)?;
        value = (value << 4) | d as u16;
    }
    Some(value)
}

/// Parses colon-separated groups into `out`, the last of which may be dotted IPv4.
/// Returns the number of 16-bit groups written.
fn ipv6_groups(text: &[u8], out: &mut [u16; 8]) -> Option<usize> {
    if text.is_empty() {
        return Some(0);
    }
    let mut n = 0usize;
    let pieces = text.split(|&b| b == b':');
    let count = text.iter().filter(|&&b| b == b':').count() + 1;
    for (i, piece) in pieces.enumerate() {
        if i + 1 == count && piece.contains(&b'.') {
            let v4 = parse_ipv4(piece)?;
            if n + 2 > 8 {
                return None;
            }
            out[n] = u16::from_be_bytes([v4[0], v4[1]]);
            out[n + 1] = u16::from_be_bytes([v4[2], v4[3]]);
            n += 2;
        } else {
            if n == 8 {
                return None;
            }
            out[n] = hex_group(piece)?;
            n += 1;
        }
    }
    Some(n)
}

fn parse_ipv6(text: &[u8]) -> Option<[u8; 16]> {
    if text.len() > 45 {
        return None;
    }
    let mut groups = [0u16; 8];
    let position = text.windows(2).position(|w| w == b"::");
    let total = match position {
        None => {
            let n = ipv6_groups(text, &mut groups)?;
            if n != 8 {
                return None;
            }
            groups
        }
        Some(p) => {
            let (head, tail) = (&text[..p], &text[p + 2..]);
            // One "::" only; a dotted IPv4 part only at the very end (RFC 4291 2.2).
            if tail.windows(2).any(|w| w == b"::") || head.contains(&b'.') {
                return None;
            }
            let mut h = [0u16; 8];
            let mut t = [0u16; 8];
            let hn = ipv6_groups(head, &mut h)?;
            let tn = ipv6_groups(tail, &mut t)?;
            // "::" stands for at least one group of zeros.
            if hn + tn > 7 {
                return None;
            }
            let mut all = [0u16; 8];
            all[..hn].copy_from_slice(&h[..hn]);
            all[8 - tn..].copy_from_slice(&t[..tn]);
            all
        }
    };
    let mut out = [0u8; 16];
    for (i, g) in total.iter().enumerate() {
        out[2 * i..2 * i + 2].copy_from_slice(&g.to_be_bytes());
    }
    Some(out)
}

impl ServerName {
    /// Classifies and validates a host string (see the module documentation).
    pub fn parse(host: &[u8]) -> Result<ServerName, ErrorKind> {
        let invalid = ErrorKind::InvalidHostName;
        if host.is_empty() || host.len() > MAX_HOST_NAME + 2 {
            return Err(invalid);
        }
        if host[0] == b'[' {
            if host[host.len() - 1] != b']' {
                return Err(invalid);
            }
            return parse_ipv6(&host[1..host.len() - 1]).map(ServerName::Ipv6).ok_or(invalid);
        }
        if host.contains(&b':') {
            return parse_ipv6(host).map(ServerName::Ipv6).ok_or(invalid);
        }
        if host.len() > MAX_HOST_NAME {
            return Err(invalid);
        }
        let last = host.rsplit(|&b| b == b'.').next().unwrap_or(host);
        if !last.is_empty() && last.iter().all(u8::is_ascii_digit) {
            return parse_ipv4(host).map(ServerName::Ipv4).ok_or(invalid);
        }
        if !host.split(|&b| b == b'.').all(valid_label) {
            return Err(invalid);
        }
        let mut name = DnsName { bytes: [0; MAX_HOST_NAME], len: host.len() as u8 };
        for (slot, b) in name.bytes.iter_mut().zip(host) {
            *slot = b.to_ascii_lowercase();
        }
        Ok(ServerName::Dns(name))
    }
}

/// Whether a presented dNSName matches the reference DNS name (lower case, valid).
pub fn dns_matches(presented: &[u8], reference: &[u8]) -> bool {
    if presented.is_empty() || presented.len() > MAX_HOST_NAME {
        return false;
    }
    let wildcard = presented.starts_with(b"*.");
    let fixed = if wildcard { &presented[2..] } else { presented };
    // Every label after an optional leading "*" must be a valid LDH label; this also
    // refuses a second "*", a trailing dot and empty labels.
    if !fixed.split(|&b| b == b'.').all(valid_label) {
        return false;
    }
    if !wildcard {
        return presented.eq_ignore_ascii_case(reference);
    }
    // "*" plus at least two labels (D-115 O-13).
    if !fixed.contains(&b'.') {
        return false;
    }
    // The reference must be exactly one non-empty label followed by `fixed`.
    match reference.iter().position(|&b| b == b'.') {
        Some(dot) if dot > 0 => reference[dot + 1..].eq_ignore_ascii_case(fixed),
        _ => false,
    }
}

/// Matches a server name against the contents of a checked GeneralNames SEQUENCE.
pub fn matches(general_names: &[u8], name: &ServerName) -> Result<bool, ErrorKind> {
    let mut r = Reader::new(general_names);
    while !r.is_empty() {
        let entry = r.read_any()?;
        let hit = match (name, entry.tag) {
            (ServerName::Dns(d), GN_DNS) => dns_matches(entry.content, d.as_bytes()),
            (ServerName::Ipv4(a), GN_IP) => entry.content == a,
            (ServerName::Ipv6(a), GN_IP) => entry.content == a,
            _ => false,
        };
        if hit {
            return Ok(true);
        }
    }
    Ok(false)
}
