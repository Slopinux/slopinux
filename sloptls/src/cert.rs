//! X.509 certificates (RFC 5280 section 4.1), parsed strictly and without copying.
//!
//! ```text
//! Certificate ::= SEQUENCE { tbsCertificate TBSCertificate,
//!     signatureAlgorithm AlgorithmIdentifier, signatureValue BIT STRING }
//! TBSCertificate ::= SEQUENCE { version [0] EXPLICIT Version DEFAULT v1,
//!     serialNumber INTEGER, signature AlgorithmIdentifier, issuer Name,
//!     validity SEQUENCE { notBefore Time, notAfter Time }, subject Name,
//!     subjectPublicKeyInfo SEQUENCE { algorithm AlgorithmIdentifier,
//!                                     subjectPublicKey BIT STRING },
//!     issuerUniqueID [1] IMPLICIT BIT STRING OPTIONAL,  -- v2, v3
//!     subjectUniqueID [2] IMPLICIT BIT STRING OPTIONAL, -- v2, v3
//!     extensions [3] EXPLICIT Extensions OPTIONAL }     -- v3
//! ```
//!
//! [`Certificate::parse`] fails on anything that is not this structure in strict DER,
//! and on these profile rules: the inner and outer signature algorithm encodings are
//! identical (4.1.1.2); the serial number is positive and at most 20 bytes (4.1.2.2);
//! the issuer is not empty (4.1.2.4); an empty subject needs a critical subjectAltName
//! (4.1.2.6); extensions only in v3 and unique identifiers only in v2/v3 (4.1.2.1); the
//! extension rules of [`crate::extensions`]. An algorithm or key that is merely not
//! accepted (SHA-1, DSA, a 1,024-bit RSA key) does not stop parsing: it is kept as an
//! error that validation reports, so such certificates can still be read.

use crate::algorithm::{self, PublicKey, SignatureAlgorithm};
use crate::der::{self, tag, Reader};
use crate::error::{ErrorKind, Limit};
use crate::extensions::{self, Extensions};
use crate::limits;
use crate::name;
use crate::time::{self, UnixTime};

/// A parsed certificate. Every slice borrows from the input.
#[derive(Clone, Copy, Debug)]
pub struct Certificate<'a> {
    der: &'a [u8],
    tbs: &'a [u8],
    version: u8,
    serial: &'a [u8],
    signature_algorithm: Result<SignatureAlgorithm, ErrorKind>,
    issuer: &'a [u8],
    subject: &'a [u8],
    subject_is_empty: bool,
    not_before: UnixTime,
    not_after: UnixTime,
    public_key: Result<PublicKey<'a>, ErrorKind>,
    signature: &'a [u8],
    extensions: Extensions<'a>,
}

impl<'a> Certificate<'a> {
    /// Parses one DER certificate; `der` must hold exactly the certificate.
    pub fn parse(der: &'a [u8]) -> Result<Certificate<'a>, ErrorKind> {
        if der.len() > limits::MAX_CERTIFICATE_LEN {
            return Err(ErrorKind::TooLarge(Limit::CertificateSize));
        }
        let outer = der::single(der, tag::SEQUENCE)?;
        let mut r = Reader::new(outer.content);
        let tbs = r.read(tag::SEQUENCE)?;
        let outer_algorithm = r.read(tag::SEQUENCE)?;
        let signature = der::octet_aligned_bits(r.content(tag::BIT_STRING)?)?;
        r.finish()?;

        let mut t = Reader::new(tbs.content);
        let version = match t.optional(tag::context_constructed(0))? {
            None => 1,
            Some(v) => match der::small_unsigned(der::single(v.content, tag::INTEGER)?.content)? {
                // v1 is the DEFAULT, which DER omits.
                0 => return Err(ErrorKind::Malformed("version v1 encoded explicitly")),
                1 => 2,
                2 => 3,
                _ => return Err(ErrorKind::Malformed("version")),
            },
        };
        let serial = der::integer(t.content(tag::INTEGER)?)?;
        if serial[0] & 0x80 != 0 || serial == [0] {
            return Err(ErrorKind::Malformed("serial number not positive"));
        }
        let serial = der::unsigned_integer(serial)?;
        if serial.len() > 20 {
            return Err(ErrorKind::Malformed("serial number longer than 20 bytes"));
        }
        let inner_algorithm = t.read(tag::SEQUENCE)?;
        let issuer = t.read(tag::SEQUENCE)?;
        if name::check_name(issuer.content)? {
            return Err(ErrorKind::Malformed("empty issuer name"));
        }
        let mut validity = t.nested(tag::SEQUENCE)?;
        let not_before = time::parse_time(&validity.read_any()?)?;
        let not_after = time::parse_time(&validity.read_any()?)?;
        validity.finish()?;
        let subject = t.read(tag::SEQUENCE)?;
        let subject_is_empty = name::check_name(subject.content)?;
        let spki = t.read(tag::SEQUENCE)?;
        // The structure of the key info is checked here; the key itself may be one
        // this library does not accept, which validation reports.
        {
            let mut s = Reader::new(spki.content);
            let alg = s.content(tag::SEQUENCE)?;
            let mut a = Reader::new(alg);
            der::oid(a.content(tag::OID)?)?;
            if !a.is_empty() {
                a.read_any()?;
            }
            a.finish()?;
            der::octet_aligned_bits(s.content(tag::BIT_STRING)?)?;
            s.finish()?;
        }
        let public_key = match algorithm::public_key(spki.content) {
            Err(ErrorKind::Der(e)) => return Err(ErrorKind::Der(e)),
            other => other,
        };
        for (n, name) in [(1u8, "issuerUniqueID"), (2u8, "subjectUniqueID")] {
            if let Some(u) = t.optional(tag::context_primitive(n))? {
                if version < 2 {
                    return Err(ErrorKind::Malformed(name));
                }
                // A BIT STRING with any unused-bits count; not processed (4.1.2.8).
                match u.content.split_first() {
                    Some((&unused, rest)) if unused <= 7 && (unused == 0 || !rest.is_empty()) => {}
                    _ => return Err(ErrorKind::Der(der::DerError::BadBitString)),
                }
            }
        }
        let extensions = match t.optional(tag::context_constructed(3))? {
            None => Extensions::default(),
            Some(e) => {
                if version != 3 {
                    return Err(ErrorKind::Malformed("extensions in a v1/v2 certificate"));
                }
                extensions::parse(e.content)?
            }
        };
        t.finish()?;

        if subject_is_empty && !extensions.subject_alt_name_critical {
            return Err(ErrorKind::Malformed("empty subject without critical subjectAltName"));
        }
        if inner_algorithm.encoded != outer_algorithm.encoded {
            return Err(ErrorKind::SignatureAlgorithmMismatch);
        }
        let signature_algorithm = match algorithm::signature_algorithm(outer_algorithm.content) {
            Err(ErrorKind::Der(e)) => return Err(ErrorKind::Der(e)),
            other => other,
        };
        Ok(Certificate {
            der,
            tbs: tbs.encoded,
            version,
            serial,
            signature_algorithm,
            issuer: issuer.encoded,
            subject: subject.encoded,
            subject_is_empty,
            not_before,
            not_after,
            public_key,
            signature,
            extensions,
        })
    }

    /// The whole certificate as given to [`Certificate::parse`].
    pub fn der(&self) -> &'a [u8] {
        self.der
    }
    /// The exact encoded tbsCertificate: the bytes the issuer signed.
    pub fn tbs(&self) -> &'a [u8] {
        self.tbs
    }
    /// 1, 2 or 3.
    pub fn version(&self) -> u8 {
        self.version
    }
    /// The serial number, big-endian, without a sign byte.
    pub fn serial(&self) -> &'a [u8] {
        self.serial
    }
    /// The signature algorithm, or why it is not accepted.
    pub fn signature_algorithm(&self) -> Result<SignatureAlgorithm, ErrorKind> {
        self.signature_algorithm
    }
    /// The encoded issuer Name (the whole SEQUENCE).
    pub fn issuer(&self) -> &'a [u8] {
        self.issuer
    }
    /// The encoded subject Name (the whole SEQUENCE).
    pub fn subject(&self) -> &'a [u8] {
        self.subject
    }
    pub fn subject_is_empty(&self) -> bool {
        self.subject_is_empty
    }
    pub fn not_before(&self) -> UnixTime {
        self.not_before
    }
    pub fn not_after(&self) -> UnixTime {
        self.not_after
    }
    /// The subject public key, or why it is not accepted. The size policy is not
    /// applied here ([`PublicKey::check_policy`]).
    pub fn public_key(&self) -> Result<PublicKey<'a>, ErrorKind> {
        self.public_key
    }
    /// The signature value (the BIT STRING's bytes).
    pub fn signature(&self) -> &'a [u8] {
        self.signature
    }
    pub fn extensions(&self) -> &Extensions<'a> {
        &self.extensions
    }
    /// RFC 5280 6.1.3 (a)(1): this certificate's signature verifies with `issuer`'s
    /// key, under an accepted algorithm that fits that key (D-110 answer 3), over the
    /// exact encoded tbsCertificate. The issuer's key is held to the key policy.
    pub fn verify_signature_by(&self, issuer: &Certificate<'_>) -> Result<(), ErrorKind> {
        let algorithm = self.signature_algorithm?;
        let key = issuer.public_key?;
        key.check_policy()?;
        crate::verify::verify(algorithm, &key, self.tbs, self.signature, ErrorKind::BadSignature)
    }

    /// Subject and issuer are the same encoded name (RFC 5280 6.1: "self-issued").
    pub fn is_self_issued(&self) -> bool {
        self.subject == self.issuer
    }
}
