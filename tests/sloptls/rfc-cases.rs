//! Official certificates: RFC 5280 appendix C.1-C.3 and the three certificates of
//! RFC 8448's traces (rfc-certs.rs, extracted by gen/extract-rfc-certs.py, which also
//! checked C.1's and C.2's RSA/SHA-1 signatures with exact integers).

use sloptls::algorithm::{bit_length, Hash, PublicKey, SignatureAlgorithm};
use sloptls::error::{ErrorKind, Position};
use sloptls::extensions::BasicConstraints;
use sloptls::host::matches;
use sloptls::{verify_server, Certificate, ServerName, TrustAnchors, UnixTime};

use crate::support::{unhex, Tally};

#[path = "rfc-certs.rs"]
mod rfc;

fn rsa_bits(c: &Certificate<'_>) -> usize {
    match c.public_key() {
        Ok(PublicKey::Rsa { modulus, .. }) => bit_length(modulus),
        _ => 0,
    }
}

fn validate(chain: &[&[u8]], anchors: &[&[u8]], host: &[u8], time: i64) -> Result<(), (ErrorKind, Position)> {
    let anchors = TrustAnchors::from_der(anchors).map_err(|(_, k)| (k, Position::Anchor))?;
    let name = ServerName::parse(host).map_err(|k| (k, Position::None))?;
    verify_server(chain, &anchors, &name, UnixTime(time)).map(|_| ()).map_err(|e| (e.kind, e.position))
}

pub fn run(t: &mut Tally) {
    let c1 = unhex(rfc::RFC5280_C1);
    let c2 = unhex(rfc::RFC5280_C2);
    let c3 = unhex(rfc::RFC5280_C3);
    t.eq((c1.len(), c2.len(), c3.len()), (578, 629, 914), "RFC 5280 appendix C sizes");

    // C.1: the self-signed CA (RSA 1024, SHA-1): parses; refused by the owners' policy.
    match Certificate::parse(&c1) {
        Ok(c) => {
            t.eq(c.version(), 3, "C.1 version");
            t.eq(c.serial(), &[17][..], "C.1 serial 17");
            t.check(c.is_self_issued(), "C.1 self-issued");
            t.eq((c.not_before().0, c.not_after().0), (1_083_335_134, 1_114_871_134), "C.1 validity 2004-04-30T14:25:34Z to 2005");
            t.eq(c.extensions().basic_constraints, Some(BasicConstraints { ca: true, path_len: None }), "C.1 cA");
            t.eq(c.extensions().key_usage, Some((1 << 5) | (1 << 6)), "C.1 keyCertSign, cRLSign");
            t.eq(c.signature_algorithm(), Err(ErrorKind::Sha1Signature), "C.1 sha1WithRSAEncryption");
            t.eq(rsa_bits(&c), 1024, "C.1 RSA 1024");
            t.eq(c.public_key().and_then(|k| k.check_policy()), Err(ErrorKind::RsaKeyTooSmall), "C.1 key under the policy");
        }
        Err(e) => t.check(false, &alloc::format!("C.1 parse: {:?}", e)),
    }
    // C.2: the end entity C.1 issued; names chain byte for byte.
    match (Certificate::parse(&c2), Certificate::parse(&c1)) {
        (Ok(c), Ok(ca)) => {
            t.eq(c.serial(), &[18][..], "C.2 serial 18");
            t.eq(c.issuer(), ca.subject(), "C.2 issuer is C.1's subject, byte for byte");
            t.eq(c.extensions().basic_constraints, None, "C.2 no basicConstraints");
            t.eq(c.extensions().key_usage, Some(0b11), "C.2 digitalSignature, nonRepudiation");
            t.eq(c.signature_algorithm(), Err(ErrorKind::Sha1Signature), "C.2 SHA-1");
            let san = c.extensions().subject_alt_name.unwrap_or(&[]);
            let host = ServerName::parse(b"end.entity.example.com").map_err(|_| ErrorKind::InvalidHostName);
            t.eq(host.and_then(|h| matches(san, &h)), Ok(false), "C.2 rfc822Name never matches a host");
            t.eq(c.verify_signature_by(&ca), Err(ErrorKind::Sha1Signature), "C.2 signature not checked under SHA-1");
        }
        _ => t.check(false, "C.2 parse"),
    }
    t.eq(validate(&[&c2], &[&c1], b"www.example.com", 1_096_588_800), Err((ErrorKind::RsaKeyTooSmall, Position::Anchor)), "C.1/C.2 path refused at C.1's 1,024-bit key (the anchor's key is checked first)");
    // C.3: DSA key and dsaWithSha1: parses, both not accepted.
    match Certificate::parse(&c3) {
        Ok(c) => {
            t.eq(c.serial(), &[1, 0][..], "C.3 serial 256");
            t.eq(c.public_key().map(|_| ()), Err(ErrorKind::UnsupportedKeyAlgorithm), "C.3 DSA key");
            t.eq(c.signature_algorithm(), Err(ErrorKind::UnsupportedSignatureAlgorithm), "C.3 dsaWithSha1");
            t.check(c.extensions().subject_alt_name.is_some() && !c.extensions().policy_processing, "C.3 SAN; non-critical certificatePolicies ignored");
        }
        Err(e) => t.check(false, &alloc::format!("C.3 parse: {:?}", e)),
    }

    // RFC 8448: "rsa" (the server of sections 3-5), "ecdsa256" (section 6), "client".
    let certs: alloc::vec::Vec<alloc::vec::Vec<u8>> = rfc::RFC8448.iter().map(|h| unhex(h)).collect();
    t.eq(certs.len(), 3, "three RFC 8448 certificates");
    if certs.len() == 3 {
        let (rsa, ecdsa, client) = (&certs[0], &certs[1], &certs[2]);
        match Certificate::parse(rsa) {
            Ok(c) => {
                t.eq(c.signature_algorithm(), Ok(SignatureAlgorithm::RsaPkcs1(Hash::Sha256)), "RFC 8448 rsa: sha256WithRSAEncryption");
                t.eq(rsa_bits(&c), 1024, "RFC 8448 rsa: 1024-bit key (part 4 uses the test-only entry)");
                t.eq(c.not_after().0, 1_785_374_639, "RFC 8448 rsa: notAfter 2026-07-30T01:23:59Z");
                t.check(c.extensions().subject_alt_name.is_none(), "RFC 8448 rsa: no subjectAltName");
            }
            Err(e) => t.check(false, &alloc::format!("RFC 8448 rsa parse: {:?}", e)),
        }
        t.eq(validate(&[rsa], &[rsa], b"rsa", 1_514_764_800), Err((ErrorKind::RsaKeyTooSmall, Position::Anchor)), "RFC 8448 rsa pinned: 1024-bit key refused");
        match Certificate::parse(ecdsa) {
            Ok(c) => {
                t.eq(c.not_before().0, 1_469_841_840, "RFC 8448 ecdsa256: notBefore 2016-07-30T01:24:00Z");
                t.check(matches!(c.public_key(), Ok(PublicKey::P256(_))), "RFC 8448 ecdsa256: P-256 key");
                // The official self-signature: ECDSA-Sig-Value DER to r || s, P-256/SHA-256.
                t.eq(c.verify_signature_by(&c), Ok(()), "RFC 8448 ecdsa256 self-signature verifies");
                let mut altered = ecdsa.clone();
                let i = altered.len() / 3;
                altered[i] ^= 0x01;
                if let Ok(a) = Certificate::parse(&altered) {
                    t.eq(a.verify_signature_by(&c), Err(ErrorKind::BadSignature), "RFC 8448 ecdsa256 altered tbs");
                }
            }
            Err(e) => t.check(false, &alloc::format!("RFC 8448 ecdsa256 parse: {:?}", e)),
        }
        t.eq(validate(&[ecdsa], &[ecdsa], b"ecdsa256", 1_514_764_800), Err((ErrorKind::NoSubjectAltName, Position::Anchor)), "RFC 8448 ecdsa256 pinned: no extendedKeyUsage is accepted (O-1), no subjectAltName is not");
        t.eq(validate(&[ecdsa], &[ecdsa], b"ecdsa256", 1_800_000_000), Err((ErrorKind::Expired, Position::Anchor)), "RFC 8448 ecdsa256 expired after 2026-07-30");
        t.eq(validate(&[ecdsa], &[rsa], b"ecdsa256", 1_514_764_800), Err((ErrorKind::UnknownIssuer, Position::Received(0))), "RFC 8448 ecdsa256 not trusted");
        t.eq(Certificate::parse(client).and_then(|c| c.public_key()).and_then(|k| k.check_policy()), Err(ErrorKind::RsaKeyTooSmall), "RFC 8448 client: 1024-bit key");
    }
}
