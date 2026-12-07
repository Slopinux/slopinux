//! TLS extensions (RFC 8446 section 4.2): the types, the table of the messages each
//! may appear in, and the checks every received extension block goes through.
//!
//! For a block received in a ServerHello, HelloRetryRequest, EncryptedExtensions or a
//! CertificateEntry, in this order:
//! 1. the block is a well-formed list of (type, data) with no bytes left over
//!    (decode_error);
//! 2. no type appears twice (4.2: "There MUST NOT be more than one extension of the
//!    same type"; illegal_parameter);
//! 3. a type this table knows but that is not allowed in this message is refused with
//!    illegal_parameter (4.2, 4.3.1);
//! 4. a type the client did not offer is refused with unsupported_extension (4.2; a
//!    HelloRetryRequest may carry a cookie that was not offered, 4.1.4).
//!
//! In a CertificateRequest and a NewSessionTicket unknown types are ignored, as the RFC
//! requires (4.3.2, 4.6.1); rules 1–3 still apply.

use alloc::vec::Vec;

use crate::alert::Reason;
use crate::codec::Reader;

pub const SERVER_NAME: u16 = 0;
pub const MAX_FRAGMENT_LENGTH: u16 = 1;
pub const STATUS_REQUEST: u16 = 5;
pub const SUPPORTED_GROUPS: u16 = 10;
pub const SIGNATURE_ALGORITHMS: u16 = 13;
pub const USE_SRTP: u16 = 14;
pub const HEARTBEAT: u16 = 15;
pub const ALPN: u16 = 16;
pub const SIGNED_CERTIFICATE_TIMESTAMP: u16 = 18;
pub const CLIENT_CERTIFICATE_TYPE: u16 = 19;
pub const SERVER_CERTIFICATE_TYPE: u16 = 20;
pub const PADDING: u16 = 21;
/// RFC 8449 (record_size_limit): CH, EE. Never offered by the client; known so that the
/// RFC 8448 traces, which offer it, can be replayed (D-117).
pub const RECORD_SIZE_LIMIT: u16 = 28;
pub const PRE_SHARED_KEY: u16 = 41;
pub const EARLY_DATA: u16 = 42;
pub const SUPPORTED_VERSIONS: u16 = 43;
pub const COOKIE: u16 = 44;
pub const PSK_KEY_EXCHANGE_MODES: u16 = 45;
pub const CERTIFICATE_AUTHORITIES: u16 = 47;
pub const OID_FILTERS: u16 = 48;
pub const POST_HANDSHAKE_AUTH: u16 = 49;
pub const SIGNATURE_ALGORITHMS_CERT: u16 = 50;
pub const KEY_SHARE: u16 = 51;

/// The messages of the table in RFC 8446 4.2.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Message {
    ServerHello,
    HelloRetryRequest,
    EncryptedExtensions,
    Certificate,
    CertificateRequest,
    NewSessionTicket,
}

const CH: u8 = 1;
const SH: u8 = 2;
const EE: u8 = 4;
const CT: u8 = 8;
const CR: u8 = 16;
const NST: u8 = 32;
const HRR: u8 = 64;

/// RFC 8446 4.2's table (and RFC 8449 for record_size_limit): the messages each known
/// extension may appear in. `None`: a type this library does not know.
fn allowed_in(ty: u16) -> Option<u8> {
    Some(match ty {
        SERVER_NAME | MAX_FRAGMENT_LENGTH | SUPPORTED_GROUPS | USE_SRTP | HEARTBEAT | ALPN | CLIENT_CERTIFICATE_TYPE
        | SERVER_CERTIFICATE_TYPE | RECORD_SIZE_LIMIT => CH | EE,
        STATUS_REQUEST | SIGNED_CERTIFICATE_TIMESTAMP => CH | CR | CT,
        SIGNATURE_ALGORITHMS | CERTIFICATE_AUTHORITIES | SIGNATURE_ALGORITHMS_CERT => CH | CR,
        PADDING | PSK_KEY_EXCHANGE_MODES | POST_HANDSHAKE_AUTH => CH,
        KEY_SHARE | SUPPORTED_VERSIONS => CH | SH | HRR,
        PRE_SHARED_KEY => CH | SH,
        EARLY_DATA => CH | EE | NST,
        COOKIE => CH | HRR,
        OID_FILTERS => CR,
        _ => return None,
    })
}

fn bit(message: Message) -> u8 {
    match message {
        Message::ServerHello => SH,
        Message::HelloRetryRequest => HRR,
        Message::EncryptedExtensions => EE,
        Message::Certificate => CT,
        Message::CertificateRequest => CR,
        Message::NewSessionTicket => NST,
    }
}

/// A set of extension types (one bit per possible value: no quadratic duplicate
/// search, whatever the block holds).
pub struct TypeSet {
    bits: Vec<u64>,
}

impl TypeSet {
    pub fn new() -> TypeSet {
        TypeSet { bits: alloc::vec![0; 1024] }
    }

    /// Adds `ty`; false if it was already there.
    pub fn insert(&mut self, ty: u16) -> bool {
        let (w, b) = (usize::from(ty >> 6), ty & 63);
        let fresh = self.bits[w] & (1 << b) == 0;
        self.bits[w] |= 1 << b;
        fresh
    }

    pub fn contains(&self, ty: u16) -> bool {
        self.bits[usize::from(ty >> 6)] & (1 << (ty & 63)) != 0
    }
}

impl Default for TypeSet {
    fn default() -> TypeSet {
        TypeSet::new()
    }
}

/// The extensions of one received block, after the checks of the module
/// documentation, in the order received.
pub struct Block<'a> {
    pub entries: Vec<(u16, &'a [u8])>,
}

impl<'a> Block<'a> {
    pub fn get(&self, ty: u16) -> Option<&'a [u8]> {
        self.entries.iter().find(|e| e.0 == ty).map(|e| e.1)
    }
}

/// Parses and checks the extension list `data` (the contents of the
/// `Extension extensions<..>` vector) received in `message`. `offered` is the set of
/// types the client sent in its ClientHello.
pub fn parse<'a>(data: &'a [u8], message: Message, offered: &TypeSet) -> Result<Block<'a>, Reason> {
    let mut r = Reader::new(data);
    let mut seen = TypeSet::new();
    let mut entries = Vec::new();
    let ignore_unknown = matches!(message, Message::CertificateRequest | Message::NewSessionTicket);
    while !r.is_empty() {
        let ty = r.u16().map_err(|_| Reason::Decode("extension"))?;
        let body = r.vec16().map_err(|_| Reason::Decode("extension"))?;
        if !seen.insert(ty) {
            return Err(Reason::Illegal("duplicate extension"));
        }
        match allowed_in(ty) {
            Some(set) if set & bit(message) == 0 => return Err(Reason::Illegal("extension not allowed in this message")),
            None if ignore_unknown => continue,
            _ => {}
        }
        let solicited = match message {
            // Requests and unsolicited ticket extensions from the server (4.2).
            Message::CertificateRequest | Message::NewSessionTicket => true,
            Message::HelloRetryRequest => ty == COOKIE || offered.contains(ty),
            _ => offered.contains(ty),
        };
        if !solicited {
            return Err(Reason::UnsupportedExtension(ty));
        }
        entries.push((ty, body));
    }
    Ok(Block { entries })
}
