//! Certification path building and validation (RFC 5280 section 6) for a TLS server.
//!
//! **Building.** The path is the server's list in the order sent (RFC 8446 4.4.2: the
//! server's own certificate first, each next one certifying the one before). Walking
//! from the first certificate, at each certificate C:
//! 1. if C is byte for byte a trust anchor, the path ends with C as its anchor (this is
//!    how a self-signed or pinned server certificate is accepted, owners' answer 6);
//! 2. else, the anchors whose encoded subject equals C's encoded issuer are tried in
//!    file order: the first whose key verifies C's signature and that passes its own
//!    checks ends the path. If anchors verify C's signature but all fail their own
//!    checks, the chain is refused with the error of the first of them (owners' answer
//!    to D, 2026-12-07);
//! 3. else the next certificate in the list must have C's issuer as its subject, and
//!    the walk continues with it;
//! 4. else the chain is refused (unknown issuer, or a bad signature or refused key if
//!    an anchor had the right name). There is no reordering and no search over
//!    alternative paths (O-5).
//!
//! The certificate where the path reaches its anchor in step 1 or 2 is the anchor
//! point. Certificates after it are ignored (owners' answer to O-6, 2026-12-07): they
//! are not parsed or checked, only counted (the list has at most [`MAX_CHAIN`]
//! entries) and held to the size limit of one certificate. Certificates before it are
//! all in the path. The path, counting its anchor, has at most [`MAX_CHAIN`]
//! certificates (O-12).
//!
//! **Validation**, in the order of RFC 5280 section 6.1 (the table in docs/sloptls/README.md
//! lists every step and what is done with it). The anchor is checked first, while the
//! path is built ([`check_anchor`]), then each certificate from the one the anchor
//! issued down to the server's. The current time
//! is the caller's; validity is inclusive at both ends (4.1.2.5) with no tolerance
//! (owners' answer 5).

use alloc::vec::Vec;

use crate::anchors::TrustAnchors;
use crate::cert::Certificate;
use crate::error::{Error, ErrorKind, Limit, Position};
use crate::extensions::{KU_DIGITAL_SIGNATURE, KU_KEY_CERT_SIGN};
use crate::host::{self, ServerName};
use crate::limits::{MAX_CERTIFICATE_LEN, MAX_CHAIN};
use crate::scheme::ServerKey;
use crate::time::UnixTime;
use crate::verify;

/// 6.1.3 (a)(1), see [`Certificate::verify_signature_by`].
fn check_signature(cert: &Certificate<'_>, issuer: &Certificate<'_>) -> Result<(), ErrorKind> {
    cert.verify_signature_by(issuer)
}

/// 6.1.3 (a)(2): notBefore <= now <= notAfter.
fn check_validity(cert: &Certificate<'_>, now: UnixTime) -> Result<(), ErrorKind> {
    if now < cert.not_before() {
        return Err(ErrorKind::NotYetValid);
    }
    if now > cert.not_after() {
        return Err(ErrorKind::Expired);
    }
    Ok(())
}

/// A certificate's key is accepted: the owners' key policy, then slopcrypto's own key
/// checks (`verify::check_key`), so a key that can never verify is refused here, not
/// first when it is used.
fn check_key(cert: &Certificate<'_>) -> Result<(), ErrorKind> {
    let key = cert.public_key()?;
    key.check_policy()?;
    verify::check_key(&key)
}

/// Checks every received certificate of the path gets: an accepted signature
/// algorithm (owners' answer 2: no SHA-1) and the checks of
/// [`check_profile_except_algorithm`].
fn check_profile(cert: &Certificate<'_>) -> Result<(), ErrorKind> {
    cert.signature_algorithm()?;
    check_profile_except_algorithm(cert)
}

/// Checks every certificate of the path gets, the anchor included: version 3 (O-11), an
/// accepted key, and no extension that needs processing this library does not do
/// (6.1.4 (a), (g), (i), (j), (o) and 6.1.5 (b), (f)).
fn check_profile_except_algorithm(cert: &Certificate<'_>) -> Result<(), ErrorKind> {
    if cert.version() != 3 {
        return Err(ErrorKind::UnsupportedVersion);
    }
    check_key(cert)?;
    let ext = cert.extensions();
    if ext.name_constraints {
        return Err(ErrorKind::NameConstraints);
    }
    if ext.policy_processing {
        return Err(ErrorKind::PolicyProcessing);
    }
    if ext.unknown_critical {
        return Err(ErrorKind::UnknownCriticalExtension);
    }
    Ok(())
}

/// The checks on a certificate that issues the next one (6.1.4 (k), (n), RFC 5280
/// 4.2.1.3) and its
/// extendedKeyUsage (D-115: if present it must contain serverAuth).
fn check_issuer_role(cert: &Certificate<'_>) -> Result<(), ErrorKind> {
    let ext = cert.extensions();
    if !ext.basic_constraints.is_some_and(|b| b.ca) {
        return Err(ErrorKind::NotCa);
    }
    // 6.1.4 (n) checks keyUsage only when present; RFC 5280 4.2.1.3 requires CAs to
    // include it, so an issuer without keyUsage is refused too (D-115).
    if ext.key_usage.is_none_or(|ku| ku & KU_KEY_CERT_SIGN == 0) {
        return Err(ErrorKind::MissingKeyCertSign);
    }
    if ext.extended_key_usage.is_some_and(|e| !e.server_auth) {
        return Err(ErrorKind::NotServerAuth);
    }
    Ok(())
}

/// The checks on the server's own certificate: TLS use (RFC 8446 4.4.2.2: keyUsage, if
/// present, has digitalSignature), purpose (extendedKeyUsage, if present, lists
/// serverAuth; anyExtendedKeyUsage does not count; the owners' answer to O-1 of
/// 2026-12-07 and RFC 5280 4.2.1.12), not a CA unless it is itself the anchor (O-2),
/// and the host name (owners' answer 1, RFC 9525).
fn check_server_role(cert: &Certificate<'_>, name: &ServerName, is_anchor: bool) -> Result<(), ErrorKind> {
    let ext = cert.extensions();
    if !is_anchor && ext.basic_constraints.is_some_and(|b| b.ca) {
        return Err(ErrorKind::LeafIsCa);
    }
    if ext.key_usage.is_some_and(|ku| ku & KU_DIGITAL_SIGNATURE == 0) {
        return Err(ErrorKind::MissingDigitalSignature);
    }
    if ext.extended_key_usage.is_some_and(|e| !e.server_auth) {
        return Err(ErrorKind::NotServerAuth);
    }
    let Some(names) = ext.subject_alt_name else {
        return Err(ErrorKind::NoSubjectAltName);
    };
    if !host::matches(names, name)? {
        return Err(ErrorKind::HostNameMismatch);
    }
    Ok(())
}

/// The outcome of path building: the received certificates in the path (not the
/// anchor, which may itself be one of the received ones), parsed, and the anchor,
/// already checked as an anchor.
struct Built<'a> {
    path: Vec<Certificate<'a>>,
    anchor: Certificate<'a>,
}

/// The checks on a trust anchor that ends the path (D-115 O-9 as the owners confirmed
/// it on 2026-12-07): version 3, an accepted key, no extension this library cannot
/// process, validity at `now`, and its role. Its own signature is never judged, not
/// even its algorithm (owners' answers to O-16 and G): an anchor is trusted by being
/// in the file. `server` is the host name when the anchor is the server's own
/// certificate (pinned, answer 6), else `None` and it must be fit to issue.
fn check_anchor(anchor: &Certificate<'_>, now: UnixTime, server: Option<&ServerName>) -> Result<(), ErrorKind> {
    check_profile_except_algorithm(anchor)?;
    check_validity(anchor, now)?;
    match server {
        Some(name) => check_server_role(anchor, name, true),
        None => check_issuer_role(anchor),
    }
}

/// Parses received certificate `i` (the walk parses only as far as the path goes).
fn parse_received<'a>(received: &[&'a [u8]], i: usize) -> Result<Certificate<'a>, Error> {
    Certificate::parse(received[i]).map_err(|k| Error::new(k, Position::Received(i)))
}

/// Builds the path (module documentation). Received certificates after the one where
/// the path reaches its anchor are not looked at.
fn build<'a>(received: &[&'a [u8]], anchors: &'a TrustAnchors, name: &ServerName, now: UnixTime) -> Result<Built<'a>, Error> {
    let n = received.len();
    let at = |i: usize, kind: ErrorKind| Error::new(kind, Position::Received(i));
    let at_anchor = |kind: ErrorKind| Error::new(kind, Position::Anchor);
    // At most MAX_CHAIN entries (checked by the caller).
    let mut path: Vec<Certificate<'a>> = Vec::with_capacity(n);
    let mut cert = parse_received(received, 0)?;
    loop {
        let i = path.len();
        // 1. The certificate is itself an anchor: the path ends with it.
        if anchors.exact(received[i]).is_some() {
            let server = if i == 0 { Some(name) } else { None };
            check_anchor(&cert, now, server).map_err(at_anchor)?;
            return Ok(Built { path, anchor: cert });
        }
        // 2. Anchors named as its issuer, in file order: the first whose key verifies
        // its signature and that passes its own checks ends the path (owners' answer to
        // D, 2026-12-07). Errors: from the first anchor whose key verified, else the
        // first error (a refused anchor key at Anchor, a bad signature at Received(i)).
        let mut first_error = None;
        let mut verified_error = None;
        for a in anchors.with_subject(cert.issuer()) {
            let candidate = Certificate::parse(&a.der).map_err(at_anchor)?;
            if let Err(kind) = check_key(&candidate) {
                first_error.get_or_insert(at_anchor(kind));
                continue;
            }
            if let Err(kind) = check_signature(&cert, &candidate) {
                first_error.get_or_insert(at(i, kind));
                continue;
            }
            match check_anchor(&candidate, now, None) {
                Ok(()) => {
                    path.push(cert);
                    return Ok(Built { path, anchor: candidate });
                }
                Err(kind) => {
                    verified_error.get_or_insert(at_anchor(kind));
                }
            }
        }
        if let Some(e) = verified_error {
            return Err(e);
        }
        // 3. Else the next received certificate must be named as its issuer.
        if i + 1 >= n {
            return Err(first_error.unwrap_or(at(i, ErrorKind::UnknownIssuer)));
        }
        let next = parse_received(received, i + 1)?;
        if next.subject() != cert.issuer() {
            return Err(first_error.unwrap_or(at(i + 1, ErrorKind::IssuerMismatch)));
        }
        path.push(cert);
        cert = next;
    }
}

/// Validates the certificate list of a TLS 1.3 Certificate message (`certificates[0]`
/// is the server's) for `name` at time `now`, against `anchors`. Returns the server's
/// key on success.
pub fn verify_server(certificates: &[&[u8]], anchors: &TrustAnchors, name: &ServerName, now: UnixTime) -> Result<ServerKey, Error> {
    if certificates.is_empty() {
        return Err(Error::new(ErrorKind::EmptyChain, Position::None));
    }
    if certificates.len() > MAX_CHAIN {
        return Err(Error::new(ErrorKind::ChainTooLong, Position::None));
    }
    // The input limits hold for every received certificate, also those after the
    // anchor point, which are otherwise not looked at (owners' answer to O-6).
    for (i, der) in certificates.iter().enumerate() {
        if der.len() > MAX_CERTIFICATE_LEN {
            return Err(Error::new(ErrorKind::TooLarge(Limit::CertificateSize), Position::Received(i)));
        }
    }
    let Built { path, anchor } = build(certificates, anchors, name, now)?;
    let anchor = &anchor;
    // Owners' answer 4 and O-12: at most MAX_CHAIN certificates, counting the anchor.
    if path.len() + 1 > MAX_CHAIN {
        return Err(Error::new(ErrorKind::ChainTooLong, Position::None));
    }
    if path.is_empty() {
        // The server's own certificate is the anchor (pinned, owners' answer 6).
        return ServerKey::from_key(&anchor.public_key().map_err(|k| Error::new(k, Position::Anchor))?)
            .map_err(|k| Error::new(k, Position::Anchor));
    }

    // 6.1.2 initialisation: working key and issuer name from the anchor;
    // max_path_length = n, then the anchor's own pathLenConstraint (D-115).
    let mut working_issuer = anchor;
    let mut max_path_length = path.len();
    if let Some(p) = anchor.extensions().basic_constraints.and_then(|b| b.path_len) {
        max_path_length = max_path_length.min(usize::from(p));
    }

    // Certificates 1..n of RFC 5280 are path[n-1] (issued by the anchor) .. path[0].
    for k in (0..path.len()).rev() {
        let cert = &path[k];
        let at = |kind| Error::new(kind, Position::Received(k));
        // 6.1.3 (a)(1) signature, (a)(2) validity, (a)(4) issuer name. (a)(3)
        // revocation is not checked (owners' decision 5, D-094).
        check_signature(cert, working_issuer).map_err(at)?;
        check_validity(cert, now).map_err(at)?;
        // Defence in depth: path building already chained these names, so this check
        // cannot fail today (an equivalent mutant in TESTING.md); it keeps 6.1.3 (a)(4)
        // true if the builder ever changes.
        if cert.issuer() != working_issuer.subject() {
            return Err(at(ErrorKind::IssuerMismatch));
        }
        check_profile(cert).map_err(at)?;
        if k == 0 {
            // 6.1.5 wrap-up for the server's certificate, then its TLS checks.
            check_server_role(cert, name, false).map_err(at)?;
            return ServerKey::from_key(&cert.public_key().map_err(at)?).map_err(at);
        }
        // 6.1.4 preparation for the next certificate.
        check_issuer_role(cert).map_err(at)?;
        if !cert.is_self_issued() {
            if max_path_length == 0 {
                return Err(at(ErrorKind::PathLengthExceeded));
            }
            max_path_length -= 1;
        }
        if let Some(p) = cert.extensions().basic_constraints.and_then(|b| b.path_len) {
            max_path_length = max_path_length.min(usize::from(p));
        }
        working_issuer = cert;
    }
    // Not reached: the loop returns at k == 0 and the path is not empty.
    Err(Error::new(ErrorKind::EmptyChain, Position::None))
}
