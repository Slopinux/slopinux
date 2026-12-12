//! Handshake messages (RFC 8446 section 4): the ClientHello the client sends and the
//! parsers for every message it receives. Parsers check syntax only (decode_error);
//! what a value means is checked by the state machine in `client.rs`.
//!
//! Every parser takes the message body (after the 4-byte handshake header) and
//! requires that it is consumed exactly.

use alloc::vec::Vec;

use crate::alert::Reason;
use crate::codec::{Reader, Short, Writer};
use crate::extension;

/// HandshakeType values (RFC 8446 4).
pub mod kind {
    pub const CLIENT_HELLO: u8 = 1;
    pub const SERVER_HELLO: u8 = 2;
    pub const NEW_SESSION_TICKET: u8 = 4;
    pub const END_OF_EARLY_DATA: u8 = 5;
    pub const ENCRYPTED_EXTENSIONS: u8 = 8;
    pub const CERTIFICATE: u8 = 11;
    pub const CERTIFICATE_REQUEST: u8 = 13;
    pub const CERTIFICATE_VERIFY: u8 = 15;
    pub const FINISHED: u8 = 20;
    pub const KEY_UPDATE: u8 = 24;
    pub const MESSAGE_HASH: u8 = 254;
}

/// The SHA-256 of "HelloRetryRequest": a ServerHello with this random is a
/// HelloRetryRequest (RFC 8446 4.1.3).
pub const HRR_RANDOM: [u8; 32] = [
    0xcf, 0x21, 0xad, 0x74, 0xe5, 0x9a, 0x61, 0x11, 0xbe, 0x1d, 0x8c, 0x02, 0x1e, 0x65, 0xb8, 0x91, 0xc2, 0xa2, 0x11, 0x16, 0x7a, 0xbb,
    0x8c, 0x5e, 0x07, 0x9e, 0x09, 0xe2, 0xc8, 0xa8, 0x33, 0x9c,
];

/// The last 8 bytes of a TLS 1.2 (…01) and TLS 1.1-or-older (…00) server random from
/// a server that supports TLS 1.3 (RFC 8446 4.1.3).
pub const DOWNGRADE_TLS12: [u8; 8] = [0x44, 0x4f, 0x57, 0x4e, 0x47, 0x52, 0x44, 0x01];
pub const DOWNGRADE_TLS11: [u8; 8] = [0x44, 0x4f, 0x57, 0x4e, 0x47, 0x52, 0x44, 0x00];

pub const TLS13: u16 = 0x0304;
pub const TLS12: u16 = 0x0303;

/// The 64-space prefix and context string of the server's CertificateVerify content
/// (RFC 8446 4.4.3).
pub const SERVER_VERIFY_CONTEXT: &[u8] = b"TLS 1.3, server CertificateVerify";

/// Wraps a body in the handshake header: type and 3-byte length.
pub fn handshake(kind: u8, body: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(4 + body.len());
    out.push(kind);
    out.extend_from_slice(&[(body.len() >> 16) as u8, (body.len() >> 8) as u8, body.len() as u8]);
    out.extend_from_slice(body);
    out
}

/// What a ClientHello carries (RFC 8446 4.1.2), in the client's choice of values.
pub struct ClientHelloContent<'a> {
    pub random: &'a [u8; 32],
    pub session_id: &'a [u8],
    pub suites: &'a [u16],
    /// DNS host name for server_name (RFC 6066 3); `None` for an IP address host.
    pub server_name: Option<&'a [u8]>,
    pub groups: &'a [u16],
    /// (group, key_exchange) entries.
    pub key_shares: &'a [(u16, &'a [u8])],
    pub signature_algorithms: &'a [u16],
    pub signature_algorithms_cert: &'a [u16],
    pub alpn: &'a [&'a [u8]],
    pub cookie: Option<&'a [u8]>,
}

/// The extension types [`client_hello`] sends for `content`, in order.
pub fn client_hello_extensions(content: &ClientHelloContent<'_>) -> Vec<u16> {
    let mut v = Vec::new();
    if content.server_name.is_some() {
        v.push(extension::SERVER_NAME);
    }
    v.extend_from_slice(&[
        extension::SUPPORTED_VERSIONS,
        extension::SUPPORTED_GROUPS,
        extension::KEY_SHARE,
        extension::SIGNATURE_ALGORITHMS,
        extension::SIGNATURE_ALGORITHMS_CERT,
    ]);
    if !content.alpn.is_empty() {
        v.push(extension::ALPN);
    }
    if content.cookie.is_some() {
        v.push(extension::COOKIE);
    }
    v
}

/// Encodes a ClientHello handshake message (with its 4-byte header).
pub fn client_hello(content: &ClientHelloContent<'_>) -> Result<Vec<u8>, Short> {
    let mut out = Vec::with_capacity(512);
    let mut w = Writer::new(&mut out);
    w.u8(kind::CLIENT_HELLO);
    let msg = w.begin(3);
    w.u16(TLS12); // legacy_version
    w.bytes(content.random);
    let s = w.begin(1);
    w.bytes(content.session_id);
    w.end(s)?;
    let s = w.begin(2);
    for &suite in content.suites {
        w.u16(suite);
    }
    w.end(s)?;
    w.bytes(&[1, 0]); // legacy_compression_methods: exactly one byte, null
    let exts = w.begin(2);
    if let Some(name) = content.server_name {
        // ServerNameList with one host_name (RFC 6066 3).
        w.u16(extension::SERVER_NAME);
        let e = w.begin(2);
        let list = w.begin(2);
        w.u8(0);
        let n = w.begin(2);
        w.bytes(name);
        w.end(n)?;
        w.end(list)?;
        w.end(e)?;
    }
    w.u16(extension::SUPPORTED_VERSIONS);
    w.bytes(&[0, 3, 2, 0x03, 0x04]); // versions<2..254> = { TLS 1.3 }
    w.u16(extension::SUPPORTED_GROUPS);
    let e = w.begin(2);
    let list = w.begin(2);
    for &g in content.groups {
        w.u16(g);
    }
    w.end(list)?;
    w.end(e)?;
    w.u16(extension::KEY_SHARE);
    let e = w.begin(2);
    let list = w.begin(2);
    for &(group, key) in content.key_shares {
        w.u16(group);
        let k = w.begin(2);
        w.bytes(key);
        w.end(k)?;
    }
    w.end(list)?;
    w.end(e)?;
    for (ty, schemes) in [
        (extension::SIGNATURE_ALGORITHMS, content.signature_algorithms),
        (extension::SIGNATURE_ALGORITHMS_CERT, content.signature_algorithms_cert),
    ] {
        w.u16(ty);
        let e = w.begin(2);
        let list = w.begin(2);
        for &s in schemes {
            w.u16(s);
        }
        w.end(list)?;
        w.end(e)?;
    }
    if !content.alpn.is_empty() {
        w.u16(extension::ALPN);
        let e = w.begin(2);
        let list = w.begin(2);
        for name in content.alpn {
            let n = w.begin(1);
            w.bytes(name);
            w.end(n)?;
        }
        w.end(list)?;
        w.end(e)?;
    }
    if let Some(cookie) = content.cookie {
        w.u16(extension::COOKIE);
        let e = w.begin(2);
        let c = w.begin(2);
        w.bytes(cookie);
        w.end(c)?;
        w.end(e)?;
    }
    w.end(exts)?;
    w.end(msg)?;
    Ok(out)
}

fn decode(what: &'static str) -> impl Fn(Short) -> Reason {
    move |_| Reason::Decode(what)
}

/// A ServerHello or HelloRetryRequest (RFC 8446 4.1.3). `extensions` is `None` when
/// the message ends after the compression method, which only a TLS 1.2-or-older
/// ServerHello may do.
pub struct ServerHello<'a> {
    pub legacy_version: u16,
    pub random: &'a [u8],
    pub session_id: &'a [u8],
    pub cipher_suite: u16,
    pub compression: u8,
    pub extensions: Option<&'a [u8]>,
}

pub fn server_hello(body: &[u8]) -> Result<ServerHello<'_>, Reason> {
    let d = decode("ServerHello");
    let mut r = Reader::new(body);
    let legacy_version = r.u16().map_err(&d)?;
    let random = r.bytes(32).map_err(&d)?;
    let session_id = r.vec8().map_err(&d)?;
    if session_id.len() > 32 {
        return Err(Reason::Decode("ServerHello"));
    }
    let cipher_suite = r.u16().map_err(&d)?;
    let compression = r.u8().map_err(&d)?;
    let extensions = if r.is_empty() { None } else { Some(r.vec16().map_err(&d)?) };
    r.finish().map_err(&d)?;
    Ok(ServerHello { legacy_version, random, session_id, cipher_suite, compression, extensions })
}

/// EncryptedExtensions (4.3.1): the extension list.
pub fn encrypted_extensions(body: &[u8]) -> Result<&[u8], Reason> {
    let d = decode("EncryptedExtensions");
    let mut r = Reader::new(body);
    let list = r.vec16().map_err(&d)?;
    r.finish().map_err(&d)?;
    Ok(list)
}

/// CertificateRequest (4.3.2): context and extension list.
pub fn certificate_request(body: &[u8]) -> Result<(&[u8], &[u8]), Reason> {
    let d = decode("CertificateRequest");
    let mut r = Reader::new(body);
    let context = r.vec8().map_err(&d)?;
    let list = r.vec16().map_err(&d)?;
    r.finish().map_err(&d)?;
    Ok((context, list))
}

/// One CertificateEntry (4.4.2): cert_data<1..2^24-1> and its extension list.
pub struct CertificateEntry<'a> {
    pub cert: &'a [u8],
    pub extensions: &'a [u8],
}

/// Certificate (4.4.2): context and at most `max_entries + 1` entries (the caller
/// refuses a longer list; the rest is still checked for syntax).
pub fn certificate(body: &[u8], max_entries: usize) -> Result<(&[u8], Vec<CertificateEntry<'_>>), Reason> {
    let d = decode("Certificate");
    let mut r = Reader::new(body);
    let context = r.vec8().map_err(&d)?;
    let mut list = Reader::new(r.vec24().map_err(&d)?);
    r.finish().map_err(&d)?;
    let mut entries = Vec::new();
    while !list.is_empty() {
        let cert = list.vec24().map_err(&d)?;
        let extensions = list.vec16().map_err(&d)?;
        if cert.is_empty() {
            return Err(Reason::Decode("Certificate"));
        }
        if entries.len() <= max_entries {
            entries.push(CertificateEntry { cert, extensions });
        }
    }
    Ok((context, entries))
}

/// CertificateVerify (4.4.3): scheme and signature.
pub fn certificate_verify(body: &[u8]) -> Result<(u16, &[u8]), Reason> {
    let d = decode("CertificateVerify");
    let mut r = Reader::new(body);
    let scheme = r.u16().map_err(&d)?;
    let signature = r.vec16().map_err(&d)?;
    r.finish().map_err(&d)?;
    Ok((scheme, signature))
}

/// NewSessionTicket (4.6.1): checked for syntax and its extension list returned; the
/// ticket itself is not used (no resumption, owners' decision).
pub fn new_session_ticket(body: &[u8]) -> Result<&[u8], Reason> {
    let d = decode("NewSessionTicket");
    let mut r = Reader::new(body);
    r.u32().map_err(&d)?; // ticket_lifetime
    r.u32().map_err(&d)?; // ticket_age_add
    r.vec8().map_err(&d)?; // ticket_nonce<0..255>
    let ticket = r.vec16().map_err(&d)?; // ticket<1..2^16-1>
    let list = r.vec16().map_err(&d)?;
    r.finish().map_err(&d)?;
    if ticket.is_empty() {
        return Err(Reason::Decode("NewSessionTicket"));
    }
    Ok(list)
}

/// A list of u16 values with a 2-byte length (supported_groups, signature_algorithms):
/// non-empty and of even length.
pub fn u16_list(data: &[u8], what: &'static str) -> Result<Vec<u16>, Reason> {
    let mut r = Reader::new(data);
    let list = r.vec16().map_err(decode(what))?;
    r.finish().map_err(decode(what))?;
    if list.is_empty() || list.len() % 2 != 0 {
        return Err(Reason::Decode(what));
    }
    Ok(list.chunks(2).map(|c| u16::from(c[0]) << 8 | u16::from(c[1])).collect())
}
