//! sloptls: Slopinux's original TLS library (D-094, D-115, D-117). It parses X.509
//! certificates (strict DER), validates a TLS server's certificate chain against trust
//! anchors the user supplies (RFC 5280 section 6, within the owners' policy), checks
//! the server's host name (RFC 9525), and runs the client side of TLS 1.3 (RFC 8446):
//! record layer, key schedule and handshake, as a sans-I/O [`Client`] (part 4). HTTPS
//! in the package manager (part 5) builds on it.
//!
//! The TLS client ([`client`]): [`Client::new`] with a [`Config`] (host name, trust
//! anchors, time; the random bytes come from the kernel); then [`Client::receive`],
//! [`Client::output`]/[`Client::consume_output`], [`Client::read`], [`Client::write`],
//! [`Client::close`], [`Client::receive_eof`]; failures are [`TlsError`]s.
//!
//! The certificate API:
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
//! C slopcrypto through FFI (`verify.rs` and `crypto.rs` hold the only `unsafe` code). Like the rest
//! of Slopinux's crypto this has had no independent review and is not described as
//! secure or production-ready (AGENTS.md §8a).

#![no_std]

extern crate alloc;

pub mod alert;
pub mod algorithm;
pub mod anchors;
pub mod cert;
pub mod client;
pub mod codec;
pub mod crypto;
pub mod der;
pub mod error;
pub mod extension;
pub mod extensions;
#[cfg(sloptls_test_hooks)]
pub mod hooks;
pub mod host;
pub mod keyschedule;
pub mod limits;
pub mod message;
pub mod name;
pub mod oid;
pub mod path;
pub mod record;
pub mod scheme;
pub mod suite;
pub mod time;
pub mod verify;

pub use alert::{AlertDescription, Reason, TlsError};
pub use anchors::{AnchorError, AnchorErrorKind, LoadedAnchors, SkippedAnchor, TrustAnchors};
pub use client::{Alpn, Client, Config, Negotiated, Status};
pub use cert::Certificate;
pub use error::{Alert, Error, ErrorKind, Position};
pub use host::ServerName;
pub use path::verify_server;
pub use scheme::{ServerKey, SignatureScheme};
pub use suite::{CipherSuite, NamedGroup};
pub use time::UnixTime;
