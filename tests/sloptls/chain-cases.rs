//! The generated chains (x509-cases.rs, checked against `openssl verify` by their
//! generator) and the server key API for CertificateVerify (part 4).

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use sloptls::error::{Alert, ErrorKind, Position};
use sloptls::{verify_server, Certificate, ServerKey, ServerName, SignatureScheme, TrustAnchors, UnixTime};

use crate::support::{cases, cert, issuer_of, Tally};

fn position(p: Position) -> String {
    match p {
        Position::None => String::from("-"),
        Position::Anchor => String::from("A"),
        Position::Received(i) => format!("R{}", i),
    }
}

fn key_name(k: &ServerKey) -> &'static str {
    match k {
        ServerKey::Rsa { .. } => "rsa",
        ServerKey::P256(_) => "p256",
        ServerKey::P384(_) => "p384",
        ServerKey::Ed25519(_) => "ed25519",
    }
}

/// The outcome in the notation of the generated cases: "ok:KEY" or "Kind@POS", where
/// a kind written without parentheses matches any payload (Malformed("...")).
fn outcome(r: &Result<ServerKey, sloptls::Error>, expect: &str) -> String {
    match r {
        Ok(k) => format!("ok:{}", key_name(k)),
        Err(e) => {
            let full = format!("{:?}", e.kind);
            let kind = if expect.contains('(') { full } else { String::from(full.split('(').next().unwrap_or("")) };
            format!("{}@{}", kind, position(e.position))
        }
    }
}

pub fn run_case(c: &cases::Case) -> Result<ServerKey, sloptls::Error> {
    let ders: Vec<Vec<u8>> = c.chain.iter().map(|n| cert(n)).collect();
    let chain: Vec<&[u8]> = ders.iter().map(|d| d.as_slice()).collect();
    let anchor_ders: Vec<Vec<u8>> = c.anchors.iter().map(|n| cert(n)).collect();
    let anchor_refs: Vec<&[u8]> = anchor_ders.iter().map(|d| d.as_slice()).collect();
    let anchors = match TrustAnchors::from_der(&anchor_refs) {
        Ok(a) => a,
        Err((_, kind)) => return Err(sloptls::Error::new(kind, Position::Anchor)),
    };
    let name = ServerName::parse(c.host.as_bytes()).map_err(|k| sloptls::Error::new(k, Position::None))?;
    verify_server(&chain, &anchors, &name, UnixTime(c.time))
}

pub fn run(t: &mut Tally) {
    let mut agree = 0usize;
    for c in cases::CASES {
        let r = run_case(c);
        let got = outcome(&r, c.expect);
        t.eq(got.as_str(), c.expect, &format!("chain case {}", c.name));
        // The generator's OpenSSL verdict: equal to ours except for a named exception.
        let ours = r.is_ok();
        if c.exception.is_empty() {
            t.eq(ours, c.openssl_accepts, &format!("chain case {} agrees with OpenSSL", c.name));
            agree += 1;
        } else {
            t.eq(ours, !c.openssl_accepts, &format!("chain case {} differs from OpenSSL ({})", c.name, c.exception));
        }
    }
    t.check(agree > 0 && cases::CASES.len() >= 100, "at least 100 generated cases");

    // Errors are deterministic: the same input gives the same error twice.
    if let Some(c) = cases::CASES.iter().find(|c| c.name == "leaf-expired") {
        t.eq(run_case(c).err(), run_case(c).err(), "deterministic errors");
    }

    // ---- verify_server edge cases that the generated table does not cover
    let anchors = TrustAnchors::from_der(&[&cert("root")]).unwrap_or_default();
    let name = ServerName::parse(b"www.example.test").unwrap_or(ServerName::Ipv4([0; 4]));
    let now = UnixTime(cases::CASES[0].time);
    t.eq(verify_server(&[], &anchors, &name, now).map(|_| ()).map_err(|e| (e.kind, e.position)), Err((ErrorKind::EmptyChain, Position::None)), "empty list");
    let leaf = cert("leaf");
    let garbage: &[u8] = &[0x30, 0x00];
    let vs = |list: &[&[u8]]| verify_server(list, &anchors, &name, now).map(|_| ()).map_err(|e| (e.kind, e.position));
    t.eq(vs(&[&leaf, garbage]), Err((ErrorKind::Der(sloptls::der::DerError::Truncated), Position::Received(1))), "unparseable second certificate");
    // Owners' answer to O-6 (2026-12-07): after the anchor point nothing is parsed or
    // checked; only the count and the size limit hold for those certificates.
    let inter = cert("inter");
    let root = cert("root");
    t.eq(vs(&[&leaf, &inter, garbage]), Ok(()), "unparseable certificate after the anchor point");
    t.eq(vs(&[&leaf, &inter, &root, garbage, &[], &leaf]), Ok(()), "anything after the anchor point");
    t.eq(vs(&[&leaf, &inter, garbage, garbage, garbage, garbage, garbage, garbage]), Ok(()), "8 certificates, 6 of them ignored");
    t.eq(vs(&[&leaf, &inter, garbage, garbage, garbage, garbage, garbage, garbage, garbage]), Err((ErrorKind::ChainTooLong, Position::None)), "9 certificates even if ignored");
    let oversize = alloc::vec![0x30u8; sloptls::limits::MAX_CERTIFICATE_LEN + 1];
    let at_limit = alloc::vec![0x30u8; sloptls::limits::MAX_CERTIFICATE_LEN];
    t.eq(vs(&[&leaf, &inter, &at_limit]), Ok(()), "ignored certificate at the size limit");
    t.eq(vs(&[&leaf, &inter, &oversize]), Err((ErrorKind::TooLarge(sloptls::error::Limit::CertificateSize), Position::Received(2))), "ignored certificate over the size limit");
    // Before the anchor point every certificate is in the path (O-5): no skipping.
    t.eq(vs(&[&leaf, garbage, &inter]), Err((ErrorKind::Der(sloptls::der::DerError::Truncated), Position::Received(1))), "unparseable certificate before the anchor point");
    // A pinned server certificate ends the path at 0, whatever follows (answer to B).
    let pinned = TrustAnchors::from_der(&[&leaf]).unwrap_or_default();
    t.eq(verify_server(&[&leaf, garbage, garbage], &pinned, &name, now).map(|_| ()).map_err(|e| e.kind), Ok(()), "pinned server certificate followed by garbage");
    let empty = TrustAnchors::default();
    t.eq(verify_server(&[&leaf, &cert("inter")], &empty, &name, now).map(|_| ()).map_err(|e| e.kind), Err(ErrorKind::UnknownIssuer), "no anchors");

    // ---- ServerKey: CertificateVerify schemes and signatures (RFC 8446 4.4.3)
    // Each "issuer key" verifies the signature on a certificate it issued: the same
    // primitive a CertificateVerify uses (ECDSA in DER, RSA-PSS with salt = hash).
    let rows: &[(&str, SignatureScheme, &[SignatureScheme])] = &[
        ("inter", SignatureScheme::EcdsaSecp256r1Sha256, &[SignatureScheme::EcdsaSecp256r1Sha256]),
        ("p384-inter", SignatureScheme::EcdsaSecp384r1Sha384, &[SignatureScheme::EcdsaSecp384r1Sha384]),
        ("ed-inter", SignatureScheme::Ed25519, &[SignatureScheme::Ed25519]),
        ("pss-inter-sha256", SignatureScheme::RsaPssRsaeSha256, &[SignatureScheme::RsaPssRsaeSha256, SignatureScheme::RsaPssRsaeSha384, SignatureScheme::RsaPssRsaeSha512]),
        ("pss-inter-sha384", SignatureScheme::RsaPssRsaeSha384, &[SignatureScheme::RsaPssRsaeSha256, SignatureScheme::RsaPssRsaeSha384, SignatureScheme::RsaPssRsaeSha512]),
        ("pss-inter-sha512", SignatureScheme::RsaPssRsaeSha512, &[SignatureScheme::RsaPssRsaeSha256, SignatureScheme::RsaPssRsaeSha384, SignatureScheme::RsaPssRsaeSha512]),
    ];
    for (signed, scheme, schemes) in rows {
        let signed_der = cert(signed);
        let issuer_der = cert(issuer_of(signed));
        let (Ok(signed_cert), Ok(issuer)) = (Certificate::parse(&signed_der), Certificate::parse(&issuer_der)) else {
            t.check(false, "parse key rows");
            continue;
        };
        let key = match issuer.public_key() {
            Ok(k) => k,
            Err(_) => {
                t.check(false, "issuer key");
                continue;
            }
        };
        let server = match key {
            sloptls::algorithm::PublicKey::Rsa { modulus, exponent } => ServerKey::Rsa { modulus: Vec::from(modulus), exponent: Vec::from(exponent) },
            sloptls::algorithm::PublicKey::P256(k) => ServerKey::P256(k.try_into().unwrap_or([0; 65])),
            sloptls::algorithm::PublicKey::P384(k) => ServerKey::P384(k.try_into().unwrap_or([0; 97])),
            sloptls::algorithm::PublicKey::Ed25519(k) => ServerKey::Ed25519(k.try_into().unwrap_or([0; 32])),
        };
        t.eq(server.schemes(), *schemes, &format!("{} schemes", signed));
        let (msg, sig) = (signed_cert.tbs(), signed_cert.signature());
        t.eq(server.verify(*scheme, msg, sig), Ok(()), &format!("{} CertificateVerify accepted", signed));
        let mut bad = Vec::from(msg);
        bad[10] ^= 1;
        t.eq(server.verify(*scheme, &bad, sig), Err(ErrorKind::BadHandshakeSignature), &format!("{} altered message", signed));
        t.eq(server.verify(*scheme, msg, &sig[..sig.len() - 1]), Err(ErrorKind::BadHandshakeSignature), &format!("{} short signature", signed));
        t.eq(server.verify(SignatureScheme::RsaPkcs1Sha256, msg, sig), Err(ErrorKind::SchemeNotAllowed), &format!("{} PKCS#1 v1.5 never in CertificateVerify", signed));
        let foreign = if matches!(server, ServerKey::Ed25519(_)) { SignatureScheme::EcdsaSecp256r1Sha256 } else { SignatureScheme::Ed25519 };
        t.eq(server.verify(foreign, msg, sig), Err(ErrorKind::SchemeNotAllowed), &format!("{} scheme of another key type", signed));
    }
    // A PSS signature under the wrong hash, a P-256 signature under the P-384 scheme.
    let pss = cert("pss-inter-sha256");
    if let (Ok(c), Ok(root)) = (Certificate::parse(&pss), Certificate::parse(&cert("rsa-root"))) {
        if let Ok(sloptls::algorithm::PublicKey::Rsa { modulus, exponent }) = root.public_key() {
            let k = ServerKey::Rsa { modulus: Vec::from(modulus), exponent: Vec::from(exponent) };
            t.eq(k.verify(SignatureScheme::RsaPssRsaeSha384, c.tbs(), c.signature()), Err(ErrorKind::BadHandshakeSignature), "PSS signature checked under another hash");
        }
    }
    // An off-curve P-256 key is refused as a key, not as a signature.
    let mut off = [0u8; 65];
    off[0] = 4;
    off[64] = 1;
    t.eq(ServerKey::P256(off).verify(SignatureScheme::EcdsaSecp256r1Sha256, b"m", &[0x30, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01]), Err(ErrorKind::InvalidPublicKey), "off-curve key");

    // ---- scheme code points (RFC 8446 4.2.3)
    for (s, v) in [(SignatureScheme::RsaPkcs1Sha256, 0x0401), (SignatureScheme::EcdsaSecp256r1Sha256, 0x0403), (SignatureScheme::EcdsaSecp384r1Sha384, 0x0503), (SignatureScheme::RsaPssRsaeSha256, 0x0804), (SignatureScheme::RsaPssRsaeSha512, 0x0806), (SignatureScheme::Ed25519, 0x0807)] {
        t.eq(s.to_u16(), v, "scheme code");
        t.eq(SignatureScheme::from_u16(v), Some(s), "scheme from code");
    }
    t.eq(SignatureScheme::from_u16(0x0809), None, "rsa_pss_pss_sha256 not supported");
    t.eq(SignatureScheme::from_u16(0x0201), None, "rsa_pkcs1_sha1 not supported");
    t.check(!sloptls::scheme::CERTIFICATE_VERIFY_SCHEMES.contains(&SignatureScheme::RsaPkcs1Sha256), "no PKCS#1 in CertificateVerify list");

    // ---- alerts and messages
    t.eq(ErrorKind::Expired.alert(), Alert::CertificateExpired, "expired alert");
    t.eq(ErrorKind::UnknownIssuer.alert(), Alert::UnknownCa, "unknown CA alert");
    t.eq(ErrorKind::HostNameMismatch.alert(), Alert::BadCertificate, "host mismatch alert (RFC 9525 6.6)");
    t.eq(ErrorKind::Sha1Signature.alert(), Alert::UnsupportedCertificate, "SHA-1 alert");
    t.eq(ErrorKind::BadHandshakeSignature.alert().code(), 51, "decrypt_error code");
    t.eq(Alert::UnknownCa.code(), 48, "unknown_ca code");
    for c in cases::CASES {
        if let Err(e) = run_case(c) {
            t.check(!e.kind.message().is_empty(), "error message");
        }
    }
}
