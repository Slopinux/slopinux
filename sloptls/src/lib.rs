//! sloptls: Slopinux's original TLS library (D-094, D-115). This first part parses
//! X.509 certificates (strict DER), validates a TLS server's certificate chain against
//! trust anchors the user supplies (RFC 5280 section 6, within the owners' policy) and
//! checks the server's host name (RFC 9525). The TLS 1.3 record layer and handshake
//! (part 4) and HTTPS in the package manager (part 5) build on it.
//!
//! The API for parts 4 and 5:
//! - [`TrustAnchors::from_pem`]: the trust anchors from a PEM file's bytes, with the
//!   certificates it had to skip ([`LoadedAnchors::into_parts`]);
//! - [`ServerName::parse`]: the host name the user asked for (DNS name or IP address);
//! - [`verify_server`]: the certificate list of a TLS 1.3 Certificate message, in the
//!   order received, checked for that name at a time the caller gives; returns the
//!   server's [`ServerKey`];
//! - [`ServerKey::schemes`] and [`ServerKey::verify`]: the CertificateVerify schemes
//!   the key allows and the check of that signature;
//! - every error is an [`Error`] whose kind has a TLS [`Alert`] and a user message.
//!
//! Everything parsed is treated as hostile; every limit is in [`limits`]. The crypto is
//! C slopcrypto through FFI (`verify.rs` holds the only `unsafe` code). Like the rest
//! of Slopinux's crypto this has had no independent review and is not described as
//! secure or production-ready (AGENTS.md §8a).

#![no_std]

extern crate alloc;

pub mod algorithm;
pub mod anchors;
pub mod cert;
pub mod der;
pub mod error;
pub mod extensions;
pub mod host;
pub mod limits;
pub mod name;
pub mod oid;
pub mod path;
pub mod scheme;
pub mod time;
pub mod verify;

pub use anchors::{AnchorError, AnchorErrorKind, LoadedAnchors, SkippedAnchor, TrustAnchors};
pub use cert::Certificate;
pub use error::{Alert, Error, ErrorKind, Position};
pub use host::ServerName;
pub use path::verify_server;
pub use scheme::{ServerKey, SignatureScheme};
pub use time::UnixTime;
