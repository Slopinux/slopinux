//! Errors of certificate parsing, chain validation and host name checks.
//!
//! Each [`ErrorKind`] has a fixed TLS alert ([`ErrorKind::alert`], RFC 8446 section
//! 6.2) for the handshake (part 4) and a one-line message for the user
//! ([`ErrorKind::message`], used by the package manager in part 5). An [`Error`] also
//! says which certificate caused it.

use crate::der::DerError;

/// TLS alert descriptions (RFC 8446 section 6.2) that certificate errors map to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Alert {
    /// 42: corrupt, signature does not verify, wrong host name.
    BadCertificate,
    /// 43: an algorithm, key or feature this library does not accept.
    UnsupportedCertificate,
    /// 45: outside its validity period.
    CertificateExpired,
    /// 46: valid but not acceptable for this use (CA flag, key usage, purpose, path).
    CertificateUnknown,
    /// 47: a CertificateVerify scheme that does not fit the key.
    IllegalParameter,
    /// 48: no trust anchor issued the chain.
    UnknownCa,
    /// 51: a CertificateVerify signature that does not verify.
    DecryptError,
    /// 80: slopcrypto failed in a way no input should cause.
    InternalError,
}

impl Alert {
    /// The alert description byte.
    pub fn code(self) -> u8 {
        match self {
            Alert::BadCertificate => 42,
            Alert::UnsupportedCertificate => 43,
            Alert::CertificateExpired => 45,
            Alert::CertificateUnknown => 46,
            Alert::IllegalParameter => 47,
            Alert::UnknownCa => 48,
            Alert::DecryptError => 51,
            Alert::InternalError => 80,
        }
    }
}

/// Which limit of [`crate::limits`] an input exceeded.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Limit {
    CertificateSize,
    Extensions,
    SubjectAltNames,
    ExtendedKeyUsages,
    NameRdns,
    RdnAttributes,
    Anchors,
}

/// What went wrong.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErrorKind {
    // ---- encoding (bad_certificate)
    /// Not strict DER.
    Der(DerError),
    /// DER, but not a certificate as RFC 5280 section 4 defines it (the field named).
    Malformed(&'static str),
    /// An input over one of the limits in [`crate::limits`].
    TooLarge(Limit),
    /// The same extension twice (RFC 5280 section 4.2).
    DuplicateExtension,

    // ---- what this library does not accept (unsupported_certificate)
    /// A version 1 or 2 certificate (D-115: only version 3 is accepted).
    UnsupportedVersion,
    /// A SHA-1 signature anywhere in the chain (owners' answer 2 of 2026-12-07).
    Sha1Signature,
    /// A signature algorithm other than RSA PKCS#1 v1.5 or PSS with SHA-256/384/512,
    /// ECDSA with SHA-256/384, or Ed25519.
    UnsupportedSignatureAlgorithm,
    /// RSA-PSS parameters other than: hash SHA-256/384/512, MGF1 with the same hash,
    /// salt as long as the hash, trailer field 1 (D-110 answer 5).
    PssParameters,
    /// The certificate's two signature algorithm fields differ (RFC 5280 4.1.1.2).
    SignatureAlgorithmMismatch,
    /// The signature algorithm does not fit the issuer's key, including an ECDSA curve
    /// with the other curve's hash (D-110 answer 3).
    AlgorithmKeyMismatch,
    /// A key type other than RSA (rsaEncryption), EC P-256/P-384 or Ed25519.
    UnsupportedKeyAlgorithm,
    /// An EC key on a curve other than P-256 or P-384, or with explicit parameters.
    UnsupportedCurve,
    /// An EC public key in compressed form (D-110 answer 6).
    CompressedPoint,
    /// An RSA modulus under 2,048 bits (owners' answer 2 of 2026-12-07; D-110 answer 1).
    RsaKeyTooSmall,
    /// An RSA modulus over 4,096 bits (D-110 answer 1).
    RsaKeyTooLarge,
    /// An RSA public exponent other than 65537 (D-110 answer 2).
    RsaExponent,
    /// slopcrypto refused the key as unusable (EINVAL): off the curve, even modulus, ...
    InvalidPublicKey,
    /// An extension marked critical that this library does not process.
    UnknownCriticalExtension,
    /// A name constraints extension (owners' answer 3: not implemented, never ignored).
    NameConstraints,
    /// Policy processing would be needed (policy constraints, policy mappings, inhibit
    /// anyPolicy, or critical certificate policies): not implemented, so refused.
    PolicyProcessing,

    // ---- signatures (bad_certificate)
    /// A certificate signature that does not verify.
    BadSignature,

    // ---- time (certificate_expired)
    Expired,
    NotYetValid,

    // ---- the path (unknown_ca, bad_certificate, certificate_unknown)
    /// The server sent no certificate.
    EmptyChain,
    /// More than [`crate::limits::MAX_CHAIN`] certificates (owners' answer 4).
    ChainTooLong,
    /// No trust anchor issued the last certificate of the path.
    UnknownIssuer,
    /// The next certificate in the list is not the issuer of the one before it.
    IssuerMismatch,
    /// Certificates after the end of the path that are not a copy of its anchor.
    UnusedCertificates,
    /// An issuing certificate without basicConstraints cA (RFC 5280 6.1.4 (k)).
    NotCa,
    /// Too many intermediate certificates for a pathLenConstraint (6.1.4 (l)).
    PathLengthExceeded,
    /// An issuer whose keyUsage lacks keyCertSign (6.1.4 (n)).
    MissingKeyCertSign,
    /// A server certificate whose keyUsage lacks digitalSignature (RFC 8446 4.4.2.2).
    MissingDigitalSignature,
    /// No serverAuth in extendedKeyUsage, or no extendedKeyUsage on the server
    /// certificate (D-115 open question).
    NotServerAuth,
    /// A server certificate with cA TRUE that is not itself a trust anchor (D-115).
    LeafIsCa,

    // ---- host name (bad_certificate)
    /// The server certificate has no subjectAltName (owners' answer 1: never the CN).
    NoSubjectAltName,
    /// No subjectAltName entry matches the host name.
    HostNameMismatch,
    /// The host name given by the caller is not a valid DNS name or IP address.
    InvalidHostName,

    // ---- CertificateVerify helpers (part 4)
    /// A signature scheme that the server's key cannot be used with.
    SchemeNotAllowed,
    /// A CertificateVerify signature that does not verify.
    BadHandshakeSignature,
    /// slopcrypto failed with an errno other than EINVAL or EBADMSG.
    CryptoFailure,
}

impl ErrorKind {
    /// The TLS alert to send for this error.
    pub fn alert(self) -> Alert {
        use ErrorKind::*;
        match self {
            Der(_) | Malformed(_) | TooLarge(_) | DuplicateExtension | BadSignature
            | IssuerMismatch | UnusedCertificates | NoSubjectAltName | HostNameMismatch
            | InvalidHostName => Alert::BadCertificate,
            UnsupportedVersion | Sha1Signature | UnsupportedSignatureAlgorithm
            | PssParameters | SignatureAlgorithmMismatch | AlgorithmKeyMismatch
            | UnsupportedKeyAlgorithm | UnsupportedCurve | CompressedPoint | RsaKeyTooSmall
            | RsaKeyTooLarge | RsaExponent | InvalidPublicKey | UnknownCriticalExtension
            | NameConstraints | PolicyProcessing => Alert::UnsupportedCertificate,
            Expired | NotYetValid => Alert::CertificateExpired,
            EmptyChain | ChainTooLong | NotCa | PathLengthExceeded | MissingKeyCertSign
            | MissingDigitalSignature | NotServerAuth | LeafIsCa => Alert::CertificateUnknown,
            UnknownIssuer => Alert::UnknownCa,
            SchemeNotAllowed => Alert::IllegalParameter,
            BadHandshakeSignature => Alert::DecryptError,
            CryptoFailure => Alert::InternalError,
        }
    }

    /// A short explanation for the user.
    pub fn message(self) -> &'static str {
        use ErrorKind::*;
        match self {
            Der(_) => "certificate is not valid DER",
            Malformed(_) => "certificate is malformed",
            TooLarge(_) => "certificate exceeds a size limit",
            DuplicateExtension => "certificate repeats an extension",
            UnsupportedVersion => "only version 3 certificates are accepted",
            Sha1Signature => "SHA-1 signatures are refused",
            UnsupportedSignatureAlgorithm => "unsupported signature algorithm",
            PssParameters => "RSA-PSS parameters outside the accepted policy",
            SignatureAlgorithmMismatch => "the certificate's two signature algorithm fields differ",
            AlgorithmKeyMismatch => "signature algorithm does not match the issuer's key",
            UnsupportedKeyAlgorithm => "unsupported public key type",
            UnsupportedCurve => "unsupported elliptic curve",
            CompressedPoint => "compressed elliptic curve points are refused",
            RsaKeyTooSmall => "RSA keys under 2048 bits are refused",
            RsaKeyTooLarge => "RSA keys over 4096 bits are refused",
            RsaExponent => "RSA public exponents other than 65537 are refused",
            InvalidPublicKey => "public key is invalid",
            UnknownCriticalExtension => "certificate has an unsupported critical extension",
            NameConstraints => "name constraints are not supported; the chain is refused",
            PolicyProcessing => "certificate policy constraints are not supported; the chain is refused",
            BadSignature => "certificate signature does not verify",
            Expired => "certificate has expired",
            NotYetValid => "certificate is not yet valid",
            EmptyChain => "the server sent no certificate",
            ChainTooLong => "certificate chain is longer than 8 certificates",
            UnknownIssuer => "certificate is not issued by a trusted certificate authority",
            IssuerMismatch => "certificates are not in issuing order",
            UnusedCertificates => "the server sent certificates that are not part of the chain",
            NotCa => "an issuing certificate is not a CA certificate",
            PathLengthExceeded => "certificate chain exceeds a path length constraint",
            MissingKeyCertSign => "an issuing certificate may not sign certificates",
            MissingDigitalSignature => "the server certificate may not be used for signatures",
            NotServerAuth => "certificate is not valid for server authentication",
            LeafIsCa => "the server certificate is a CA certificate",
            NoSubjectAltName => "the server certificate has no subject alternative names",
            HostNameMismatch => "the server certificate does not match the host name",
            InvalidHostName => "invalid host name",
            SchemeNotAllowed => "signature scheme does not fit the server's key",
            BadHandshakeSignature => "the server's handshake signature does not verify",
            CryptoFailure => "internal error in the crypto library",
        }
    }
}

impl From<DerError> for ErrorKind {
    fn from(e: DerError) -> ErrorKind {
        ErrorKind::Der(e)
    }
}

/// Which certificate an error is about.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Position {
    /// Not about one certificate (an empty or too long list, a bad host name).
    None,
    /// The certificate at this index of the list the server sent; 0 is its own.
    Received(usize),
    /// The trust anchor that ends the path.
    Anchor,
}

/// An error and the certificate it is about.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Error {
    pub kind: ErrorKind,
    pub position: Position,
}

impl Error {
    pub fn new(kind: ErrorKind, position: Position) -> Error {
        Error { kind, position }
    }

    pub fn alert(&self) -> Alert {
        self.kind.alert()
    }
}
