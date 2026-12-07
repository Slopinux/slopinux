//! Certification path building and validation (RFC 5280 section 6) for a TLS server.
//!
//! **Building.** The path is the server's list in the order sent (RFC 8446 4.4.2: the
//! server's own certificate first, each next one certifying the one before). Walking
//! from the first certificate, at each certificate C:
//! 1. if C is byte for byte a trust anchor, the path ends with C as its anchor (this is
//!    how a self-signed or pinned server certificate is accepted, owners' answer 6);
//! 2. else, the anchors whose encoded subject equals C's encoded issuer are tried in
//!    file order; the first whose key verifies C's signature ends the path;
//! 3. else the next certificate in the list must have C's issuer as its subject, and
//!    the walk continues with it;
//! 4. else the chain is refused (unknown issuer, or a bad signature if an anchor had the
//!    right name). There is no reordering and no search over alternative paths.
//!
//! After the end of the path the list may hold at most one more certificate, and only
//! a byte-for-byte copy of the anchor (servers often send their root); anything else
//! is refused. The path, counting its anchor, has at most [`MAX_CHAIN`] certificates.
//!
//! **Validation**, in the order of RFC 5280 section 6.1 (the table in docs/SLOPTLS.md
//! lists every step and what is done with it). The anchor is checked first, then each
//! certificate from the one the anchor issued down to the server's. The current time
//! is the caller's; validity is inclusive at both ends (4.1.2.5) with no tolerance
//! (owners' answer 5).

use alloc::vec::Vec;

use crate::anchors::TrustAnchors;
use crate::cert::Certificate;
use crate::error::{Error, ErrorKind, Position};
use crate::extensions::{KU_DIGITAL_SIGNATURE, KU_KEY_CERT_SIGN};
use crate::host::{self, ServerName};
use crate::limits::MAX_CHAIN;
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

/// Checks every certificate of the path gets, the anchor included: version 3, an
/// accepted signature algorithm (even where the signature is not verified, so a SHA-1
/// self-signature refuses the chain, owners' answer 2), an accepted key, and no
/// extension that needs processing this library does not do (6.1.4 (a), (g), (i),
/// (j), (o) and 6.1.5 (b), (f)).
fn check_profile(cert: &Certificate<'_>) -> Result<(), ErrorKind> {
    if cert.version() != 3 {
        return Err(ErrorKind::UnsupportedVersion);
    }
    cert.signature_algorithm()?;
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
/// present, has digitalSignature), purpose (extendedKeyUsage present with serverAuth;
/// anyExtendedKeyUsage does not count; D-115), not a CA unless it is itself the anchor
/// (D-115), and the host name (owners' answer 1, RFC 9525).
fn check_server_role(cert: &Certificate<'_>, name: &ServerName, is_anchor: bool) -> Result<(), ErrorKind> {
    let ext = cert.extensions();
    if !is_anchor && ext.basic_constraints.is_some_and(|b| b.ca) {
        return Err(ErrorKind::LeafIsCa);
    }
    if ext.key_usage.is_some_and(|ku| ku & KU_DIGITAL_SIGNATURE == 0) {
        return Err(ErrorKind::MissingDigitalSignature);
    }
    if !ext.extended_key_usage.is_some_and(|e| e.server_auth) {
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

/// The outcome of path building: how many received certificates are in the path
/// (not counting the anchor, which may itself be one of them) and the anchor.
struct Built<'a> {
    length: usize,
    anchor: Certificate<'a>,
}

fn build<'a>(received: &[&'a [u8]], parsed: &[Certificate<'a>], anchors: &'a TrustAnchors) -> Result<Built<'a>, Error> {
    let n = parsed.len();
    let at = |i: usize, kind: ErrorKind| Error::new(kind, Position::Received(i));
    let mut i = 0;
    let (length, anchor, anchor_der, next) = loop {
        let cert = &parsed[i];
        if let Some(a) = anchors.exact(received[i]) {
            break (i, parsed[i], a.der.as_slice(), i + 1);
        }
        let mut first_error = None;
        let mut found = None;
        for a in anchors.with_subject(cert.issuer()) {
            let candidate = Certificate::parse(&a.der).map_err(|k| Error::new(k, Position::Anchor))?;
            // A key the policy or slopcrypto refuses is the anchor's fault; a signature
            // that does not verify, or an algorithm the key cannot take, is the fault of
            // the certificate that carries it.
            let outcome = match check_key(&candidate) {
                Err(kind) => Err(Error::new(kind, Position::Anchor)),
                Ok(()) => check_signature(cert, &candidate).map_err(|kind| at(i, kind)),
            };
            match outcome {
                Ok(()) => {
                    found = Some((candidate, a.der.as_slice()));
                    break;
                }
                Err(e) => {
                    first_error.get_or_insert(e);
                }
            }
        }
        if let Some((candidate, der)) = found {
            break (i + 1, candidate, der, i + 1);
        }
        if i + 1 < n && parsed[i + 1].subject() == cert.issuer() {
            i += 1;
            continue;
        }
        return Err(match first_error {
            Some(e) => e,
            None if i + 1 < n => at(i + 1, ErrorKind::IssuerMismatch),
            None => at(i, ErrorKind::UnknownIssuer),
        });
    };
    match &received[next.min(n)..] {
        [] => {}
        [copy] if *copy == anchor_der => {}
        _ => return Err(at(next, ErrorKind::UnusedCertificates)),
    }
    if length + 1 > MAX_CHAIN {
        return Err(Error::new(ErrorKind::ChainTooLong, Position::None));
    }
    Ok(Built { length, anchor })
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
    // At most MAX_CHAIN entries (checked above).
    let mut parsed = Vec::with_capacity(certificates.len());
    for (i, der) in certificates.iter().enumerate() {
        parsed.push(Certificate::parse(der).map_err(|k| Error::new(k, Position::Received(i)))?);
    }
    let built = build(certificates, &parsed, anchors)?;
    let path = &parsed[..built.length];
    let anchor = &built.anchor;
    let at_anchor = |kind| Error::new(kind, Position::Anchor);

    // Trust anchor (6.1.1 (d)), checked beyond RFC 5280 (D-115): profile, validity,
    // and its role (issuer of the path, or the server's certificate itself).
    check_profile(anchor).map_err(at_anchor)?;
    check_validity(anchor, now).map_err(at_anchor)?;
    if path.is_empty() {
        check_server_role(anchor, name, true).map_err(at_anchor)?;
        return ServerKey::from_key(&anchor.public_key().map_err(at_anchor)?).map_err(at_anchor);
    }
    check_issuer_role(anchor).map_err(at_anchor)?;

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
