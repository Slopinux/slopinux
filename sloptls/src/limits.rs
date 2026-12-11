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
