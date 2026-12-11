//! TLS alerts (RFC 8446 section 6) and the errors of a TLS connection.
//!
//! Every failure the client detects ends the connection with one fatal alert, chosen
//! as RFC 8446 prescribes for that failure (the [`Reason`] of a [`TlsError::Fatal`]
//! names the failure; [`Reason::alert`] is the description). Certificate failures
//! keep part 3's [`crate::Error`] and its alert. A fatal alert from the server, a
//! transport that ends without close_notify, the caller abandoning the handshake, and
//! misuse of a closed connection are the other outcomes. [`TlsError::alert`] is the
//! alert a failure calls for; whether it was actually queued (it is not when this side
//! had already sent close_notify, for example) is `Client::alert_sent`.

use crate::error::{Alert, Error};

/// The AlertDescription values of RFC 8446 section 6.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AlertDescription {
    CloseNotify,
    UnexpectedMessage,
    BadRecordMac,
    RecordOverflow,
    HandshakeFailure,
    BadCertificate,
    UnsupportedCertificate,
    CertificateRevoked,
    CertificateExpired,
    CertificateUnknown,
    IllegalParameter,
    UnknownCa,
    AccessDenied,
    DecodeError,
    DecryptError,
    ProtocolVersion,
    InsufficientSecurity,
    InternalError,
    InappropriateFallback,
    UserCanceled,
    MissingExtension,
    UnsupportedExtension,
    UnrecognizedName,
    BadCertificateStatusResponse,
    UnknownPskIdentity,
    CertificateRequired,
    NoApplicationProtocol,
}

const ALL: [(AlertDescription, u8, &str); 27] = [
    (AlertDescription::CloseNotify, 0, "close_notify"),
    (AlertDescription::UnexpectedMessage, 10, "unexpected_message"),
    (AlertDescription::BadRecordMac, 20, "bad_record_mac"),
    (AlertDescription::RecordOverflow, 22, "record_overflow"),
    (AlertDescription::HandshakeFailure, 40, "handshake_failure"),
    (AlertDescription::BadCertificate, 42, "bad_certificate"),
    (AlertDescription::UnsupportedCertificate, 43, "unsupported_certificate"),
    (AlertDescription::CertificateRevoked, 44, "certificate_revoked"),
    (AlertDescription::CertificateExpired, 45, "certificate_expired"),
    (AlertDescription::CertificateUnknown, 46, "certificate_unknown"),
    (AlertDescription::IllegalParameter, 47, "illegal_parameter"),
    (AlertDescription::UnknownCa, 48, "unknown_ca"),
    (AlertDescription::AccessDenied, 49, "access_denied"),
    (AlertDescription::DecodeError, 50, "decode_error"),
    (AlertDescription::DecryptError, 51, "decrypt_error"),
    (AlertDescription::ProtocolVersion, 70, "protocol_version"),
    (AlertDescription::InsufficientSecurity, 71, "insufficient_security"),
    (AlertDescription::InternalError, 80, "internal_error"),
    (AlertDescription::InappropriateFallback, 86, "inappropriate_fallback"),
    (AlertDescription::UserCanceled, 90, "user_canceled"),
    (AlertDescription::MissingExtension, 109, "missing_extension"),
    (AlertDescription::UnsupportedExtension, 110, "unsupported_extension"),
    (AlertDescription::UnrecognizedName, 112, "unrecognized_name"),
    (AlertDescription::BadCertificateStatusResponse, 113, "bad_certificate_status_response"),
    (AlertDescription::UnknownPskIdentity, 115, "unknown_psk_identity"),
    (AlertDescription::CertificateRequired, 116, "certificate_required"),
    (AlertDescription::NoApplicationProtocol, 120, "no_application_protocol"),
];

impl AlertDescription {
    /// The description byte.
    pub fn code(self) -> u8 {
        ALL.iter().find(|e| e.0 == self).map_or(80, |e| e.1)
    }

    /// The description for a byte, if RFC 8446 defines it.
    pub fn from_code(code: u8) -> Option<AlertDescription> {
        ALL.iter().find(|e| e.1 == code).map(|e| e.0)
    }

    /// The RFC's name ("decode_error"), or "unknown" for an undefined byte.
    pub fn name_of(code: u8) -> &'static str {
        ALL.iter().find(|e| e.1 == code).map_or("unknown", |e| e.2)
    }
}

impl From<Alert> for AlertDescription {
    fn from(a: Alert) -> AlertDescription {
        AlertDescription::from_code(a.code()).unwrap_or(AlertDescription::InternalError)
    }
}

/// Why the client ended the connection. Each reason has exactly one alert
/// ([`Reason::alert`]); the `&'static str` names the message or field concerned.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reason {
    /// A message or record that does not follow the RFC's syntax (decode_error).
    Decode(&'static str),
    /// A message or record type that is not allowed now (unexpected_message).
    Unexpected(&'static str),
    /// A record that does not decrypt (bad_record_mac, RFC 8446 5.2).
    BadRecordMac,
    /// A record or its plaintext over the size limit (record_overflow, 5.1, 5.2).
    RecordOverflow,
    /// A field that is well-formed but wrong (illegal_parameter).
    Illegal(&'static str),
    /// An extension the client did not offer, or a response it did not ask for
    /// (unsupported_extension, 4.2).
    UnsupportedExtension(u16),
    /// A required extension is absent (missing_extension).
    MissingExtension(&'static str),
    /// The server chose TLS 1.2 or older (protocol_version, 4.2.1, D.1). TLS 1.3 only
    /// (owners' decision, D-094).
    OldVersion,
    /// The server chose TLS 1.2 or older and its random carries the downgrade
    /// sentinel (illegal_parameter, 4.1.3).
    Downgrade,
    /// The server's Finished does not verify (decrypt_error, 4.4.4).
    BadFinished,
    /// The server did not confirm the offered application protocol (D-117 T-3,
    /// owners' answer 138.a of 2026-12-11; no_application_protocol).
    NoApplicationProtocol,
    /// A handshake message over the size limit of [`crate::limits`] (illegal_parameter).
    MessageTooLarge,
    /// More post-handshake messages in a row, or more NewSessionTickets in all, than
    /// [`crate::limits`] allows (unexpected_message).
    TooManyPostHandshakeMessages,
    /// More empty application data records than [`crate::limits`] allows
    /// (unexpected_message).
    TooManyEmptyRecords,
    /// The sending key reached its usage limit (RFC 8446 5.5) or a sequence number
    /// would wrap (5.3) (internal_error: the connection cannot continue).
    KeyExhausted,
    /// slopcrypto failed in a way no input should cause (internal_error).
    Crypto,
    /// The server sent close_notify before the handshake finished; the client answers
    /// with its own close_notify.
    ClosedDuringHandshake,
}

impl Reason {
    /// The alert sent for this reason.
    pub fn alert(self) -> AlertDescription {
        use AlertDescription as A;
        match self {
            Reason::Decode(_) => A::DecodeError,
            Reason::Unexpected(_) | Reason::TooManyPostHandshakeMessages | Reason::TooManyEmptyRecords => A::UnexpectedMessage,
            Reason::BadRecordMac => A::BadRecordMac,
            Reason::RecordOverflow => A::RecordOverflow,
            Reason::Illegal(_) | Reason::Downgrade | Reason::MessageTooLarge => A::IllegalParameter,
            Reason::UnsupportedExtension(_) => A::UnsupportedExtension,
            Reason::MissingExtension(_) => A::MissingExtension,
            Reason::OldVersion => A::ProtocolVersion,
            Reason::BadFinished => A::DecryptError,
            Reason::NoApplicationProtocol => A::NoApplicationProtocol,
            Reason::KeyExhausted | Reason::Crypto => A::InternalError,
            Reason::ClosedDuringHandshake => A::CloseNotify,
        }
    }

    /// A short explanation for the user.
    pub fn message(self) -> &'static str {
        match self {
            Reason::Decode(_) => "the server sent a malformed message",
            Reason::Unexpected(_) => "the server sent a message that is not allowed at this point",
            Reason::BadRecordMac => "a record from the server failed authentication",
            Reason::RecordOverflow => "the server sent an oversized record",
            Reason::Illegal(_) => "the server sent an invalid value",
            Reason::UnsupportedExtension(_) => "the server sent an extension that was not offered",
            Reason::MissingExtension(_) => "the server omitted a required extension",
            Reason::OldVersion => "the server does not support TLS 1.3 (only TLS 1.3 is accepted)",
            Reason::Downgrade => "the server selected TLS 1.2 or older although it supports TLS 1.3 (possible downgrade attack)",
            Reason::BadFinished => "the server's Finished message does not verify",
            Reason::NoApplicationProtocol => "the server did not agree to http/1.1 (ALPN)",
            Reason::MessageTooLarge => "a handshake message from the server is too large",
            Reason::TooManyPostHandshakeMessages => "the server sent too many post-handshake messages",
            Reason::TooManyEmptyRecords => "the server sent too many empty records",
            Reason::KeyExhausted => "the connection's key usage limit was reached",
            Reason::Crypto => "internal error in the crypto library",
            Reason::ClosedDuringHandshake => "the server closed the connection during the handshake",
        }
    }
}

/// How a connection failed or why an operation is refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TlsError {
    /// The client found a protocol error; it calls for `reason.alert()`.
    Fatal(Reason),
    /// The server's certificate, its CertificateVerify, or the certificate key was
    /// refused (part 3); it calls for `error.alert()`.
    Certificate(Error),
    /// The server sent this alert description (every alert but close_notify is fatal,
    /// RFC 8446 6); nothing is sent back.
    PeerAlert(u8),
    /// The transport ended before the server's close_notify, after every buffered
    /// record was processed (possible truncation; D-117 T-8); nothing is sent. The
    /// application data received before stays readable.
    Truncated,
    /// The caller closed the connection before the handshake finished; user_canceled
    /// and close_notify were queued (RFC 8446 6.1).
    Canceled,
    /// The operation is not possible in this state: writing before the handshake is
    /// complete or after either side closed. Nothing was sent; the connection is not
    /// failed by it.
    NotReady,
    /// The system's random source failed when the connection was created.
    Random,
}

impl TlsError {
    /// The alert this failure calls for, if any (user_canceled for [`TlsError::Canceled`],
    /// which is followed by close_notify). Whether the connection actually queued it
    /// is `Client::alert_sent`.
    pub fn alert(&self) -> Option<AlertDescription> {
        match self {
            TlsError::Fatal(r) => Some(r.alert()),
            TlsError::Certificate(e) => Some(e.alert().into()),
            TlsError::Canceled => Some(AlertDescription::UserCanceled),
            _ => None,
        }
    }

    /// A short explanation for the user.
    pub fn message(&self) -> &'static str {
        match self {
            TlsError::Fatal(r) => r.message(),
            TlsError::Certificate(e) => e.kind.message(),
            TlsError::PeerAlert(70) => "the server refused the protocol version (it does not support TLS 1.3; only TLS 1.3 is accepted)",
            TlsError::PeerAlert(_) => "the server sent a fatal alert",
            TlsError::Truncated => "the connection ended without a TLS close_notify (data may be truncated)",
            TlsError::Canceled => "the TLS handshake was canceled",
            TlsError::NotReady => "the TLS connection is not ready for this operation",
            TlsError::Random => "the system random source failed",
        }
    }
}
