//! Every size and count limit of the library. Each is tested at the limit and one past
//! it (`tests/sloptls/`). The limits are far above what valid certificates need and
//! keep every loop and every allocation bounded by a constant.

/// Largest certificate (whole DER encoding) parsed, in bytes.
pub const MAX_CERTIFICATE_LEN: usize = 65_536;
/// Longest accepted chain, counting the trust anchor (owners' answer 4 of 2026-12-07;
/// the anchor counts, D-115 O-12 as the owners confirmed it). The server's list may not
/// be longer either.
pub const MAX_CHAIN: usize = 8;
/// Extensions in one certificate.
pub const MAX_EXTENSIONS: usize = 64;
/// Entries in one subjectAltName.
pub const MAX_SUBJECT_ALT_NAMES: usize = 1024;
/// Key purposes in one extendedKeyUsage.
pub const MAX_EXTENDED_KEY_USAGES: usize = 64;
/// Relative distinguished names in one Name.
pub const MAX_NAME_RDNS: usize = 64;
/// Attributes in one relative distinguished name.
pub const MAX_RDN_ATTRIBUTES: usize = 16;
/// CERTIFICATE blocks in one trust-anchor file, skipped ones included.
pub const MAX_ANCHORS: usize = 1024;
/// Size of a trust-anchor file, in bytes.
pub const MAX_ANCHOR_FILE: usize = 4 * 1024 * 1024;
/// Length of a host name, in bytes (RFC 1035 2.3.4 without the root label).
pub const MAX_HOST_NAME: usize = 253;
/// Length of one DNS label, in bytes (RFC 1035 2.3.4).
pub const MAX_LABEL: usize = 63;

// ---- TLS 1.3 protocol (part 4, D-117)

/// Largest handshake message body accepted, in bytes: a Certificate message with
/// [`MAX_CHAIN`] certificates of [`MAX_CERTIFICATE_LEN`] bytes, each with its 3-byte
/// length and an (empty) 2-byte extension list, plus the context and list headers.
/// Every other message the client accepts is far smaller.
pub const MAX_HANDSHAKE_MESSAGE: usize = 1 + 3 + MAX_CHAIN * (3 + MAX_CERTIFICATE_LEN + 2);
/// Encrypted output the connection queues before `write` stops taking data, in bytes.
pub const MAX_PENDING_OUTPUT: usize = 4 * crate::record::MAX_RECORD;
/// Pending output (bytes queued and not yet consumed) never exceeds this: `write`
/// stops below [`MAX_PENDING_OUTPUT`] before its last record (at most one record more),
/// and a KeyUpdate and up to two closing alerts are far smaller than another record.
pub const MAX_OUTPUT: usize = MAX_PENDING_OUTPUT + 2 * crate::record::MAX_RECORD;
/// The output buffer's allocation never exceeds this, whatever the pattern of
/// `consume_output` calls: the sent prefix is dropped once it is at least half the
/// buffer, so the buffer holds less than twice [`MAX_OUTPUT`], and a growing `Vec` at
/// most doubles that.
pub const MAX_OUTPUT_BUFFER: usize = 4 * MAX_OUTPUT;
/// Post-handshake messages (NewSessionTicket, KeyUpdate) accepted in a row without
/// non-empty application data in between (D-117 open question T-7).
pub const MAX_POST_HANDSHAKE_RUN: usize = 32;
/// NewSessionTicket messages accepted per connection (D-117 T-7). The tickets are
/// checked and dropped (no resumption); OpenSSL sends two after a handshake, other
/// servers a few. More can only cost time.
pub const MAX_TICKETS: usize = 16;
/// Empty application data records accepted per connection (D-117 T-7). RFC 8446 5.1
/// allows them; no TLS 1.3 server is known to send them routinely, and each one costs
/// a decryption while delivering nothing.
pub const MAX_EMPTY_RECORDS: usize = 64;
