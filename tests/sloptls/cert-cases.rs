//! Certificate structure, names, extensions, algorithms, keys and the size limits.

use alloc::vec::Vec;

use sloptls::algorithm::{self, Hash, PublicKey, SignatureAlgorithm};
use sloptls::der::{self, DerError};
use sloptls::error::{ErrorKind, Limit};
use sloptls::extensions::{self, BasicConstraints};
use sloptls::limits;
use sloptls::name::check_name;
use sloptls::oid;
use sloptls::verify::{check_key, ecdsa_signature};
use sloptls::Certificate;

use crate::support::{cat, ext, int, name, oid as oid_tlv, seq, set, tlv, utf8, Tally, Tbs};

fn parse(tbs: &Tbs) -> Result<(), ErrorKind> {
    Certificate::parse(&tbs.der()).map(|_| ())
}

fn kind_of<T>(r: Result<T, ErrorKind>) -> Result<(), &'static str> {
    match r {
        Ok(_) => Ok(()),
        Err(ErrorKind::Malformed(_)) => Err("Malformed"),
        Err(ErrorKind::Der(_)) => Err("Der"),
        Err(_) => Err("other"),
    }
}

fn exts(list: &[Vec<u8>]) -> Vec<u8> {
    let refs: Vec<&[u8]> = list.iter().map(|e| e.as_slice()).collect();
    seq(&refs)
}

const BC: &[u8] = &[0x55, 0x1d, 0x13];
const KU: &[u8] = &[0x55, 0x1d, 0x0f];
const EKU: &[u8] = &[0x55, 0x1d, 0x25];
const SAN: &[u8] = &[0x55, 0x1d, 0x11];

fn ext_parse(list: &[Vec<u8>]) -> Result<extensions::Extensions<'static>, ErrorKind> {
    // Leak-free: the extensions borrow from a buffer that lives for the program, which
    // is fine for a test that runs once.
    let buf: &'static [u8] = Vec::leak(exts(list));
    extensions::parse(buf)
}

fn algorithm_of(content: &[u8]) -> Result<SignatureAlgorithm, ErrorKind> {
    algorithm::signature_algorithm(content)
}

fn alg(oid_content: &[u8], params: Option<&[u8]>) -> Vec<u8> {
    match params {
        None => cat(&[&oid_tlv(oid_content)]),
        Some(p) => cat(&[&oid_tlv(oid_content), p]),
    }
}

fn pss(hash: Option<&[u8]>, mgf: Option<(&[u8], &[u8])>, salt: Option<u8>, trailer: bool) -> Vec<u8> {
    let mut parts: Vec<Vec<u8>> = Vec::new();
    if let Some(h) = hash {
        parts.push(tlv(0xa0, &seq(&[&oid_tlv(h), &[0x05, 0x00]])));
    }
    if let Some((m, h)) = mgf {
        parts.push(tlv(0xa1, &seq(&[&oid_tlv(m), &seq(&[&oid_tlv(h), &[0x05, 0x00]])])));
    }
    if let Some(s) = salt {
        parts.push(tlv(0xa2, &int(&[s])));
    }
    if trailer {
        parts.push(tlv(0xa3, &int(&[1])));
    }
    let refs: Vec<&[u8]> = parts.iter().map(|p| p.as_slice()).collect();
    alg(oid::RSASSA_PSS, Some(&seq(&refs)))
}

fn spki(alg_content: &[u8], key: &[u8]) -> Vec<u8> {
    seq(&[&seq(&[alg_content]), &tlv(0x03, &cat(&[&[0], key]))])
}

fn rsa_key(modulus: &[u8], exponent: &[u8]) -> Vec<u8> {
    seq(&[&int(modulus), &int(exponent)])
}

fn public_key(spki_der: &[u8]) -> Result<PublicKey<'_>, ErrorKind> {
    algorithm::public_key(&spki_der[spki_der.len() - der_content_len(spki_der)..])
}

fn der_content_len(der: &[u8]) -> usize {
    match der.get(1) {
        Some(&n) if n < 0x80 => usize::from(n),
        Some(&0x81) => usize::from(der[2]),
        Some(&0x82) => usize::from(der[2]) << 8 | usize::from(der[3]),
        _ => 0,
    }
}

fn modulus(bits: usize) -> Vec<u8> {
    // A positive INTEGER content with exactly `bits` bits (odd).
    let bytes = bits.div_ceil(8);
    let mut m = alloc::vec![0xffu8; bytes];
    let top = bits - (bytes - 1) * 8;
    m[0] = ((1u16 << top) - 1) as u8;
    if m[0] & 0x80 != 0 {
        m.insert(0, 0);
    }
    m
}

pub fn run(t: &mut Tally) {
    // ---- the base certificate parses, and its fields come out
    let base = Tbs::base();
    let der = base.der();
    match Certificate::parse(&der) {
        Ok(c) => {
            t.eq(c.version(), 3, "version");
            t.eq(c.serial(), &[1][..], "serial");
            t.eq(c.not_before().0, 1_767_225_600, "notBefore 2026-01-01");
            t.eq(c.not_after().0, 1_893_456_000, "notAfter 2030-01-01");
            t.eq(c.signature_algorithm(), Ok(SignatureAlgorithm::EcdsaSha256), "algorithm");
            t.check(matches!(c.public_key(), Ok(PublicKey::P256(k)) if k.len() == 65), "P-256 key");
            t.eq(c.issuer(), &name(&["Issuer"])[..], "issuer bytes");
            t.check(!c.is_self_issued(), "not self-issued");
            t.eq(c.tbs(), &base.tbs()[..], "tbs is the exact encoding");
        }
        Err(e) => t.check(false, &alloc::format!("base certificate: {:?}", e)),
    }

    // ---- TBSCertificate structure (RFC 5280 4.1)
    let mut c = Tbs::base();
    c.version = tlv(0xa0, &int(&[0]));
    t.eq(kind_of(parse(&c)), Err("Malformed"), "explicit v1 version");
    c.version = tlv(0xa0, &int(&[3]));
    t.eq(kind_of(parse(&c)), Err("Malformed"), "version 4");
    c.version = Vec::new();
    t.eq(parse(&c), Ok(()), "v1 certificate parses");
    c.extensions = Some(alloc::vec![ext(BC, true, &seq(&[&[0x01, 0x01, 0xff]]))]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "extensions in v1");
    let mut c = Tbs::base();
    c.version = tlv(0xa0, &int(&[1]));
    c.extensions = Some(alloc::vec![ext(BC, true, &seq(&[&[0x01, 0x01, 0xff]]))]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "extensions in v2");
    c.extensions = None;
    c.unique_ids = tlv(0x81, &[0, 1, 2]);
    t.eq(parse(&c), Ok(()), "issuerUniqueID in v2");
    let mut c = Tbs::base();
    c.version = Vec::new();
    c.unique_ids = tlv(0x82, &[0, 1]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "subjectUniqueID in v1");
    let mut c = Tbs::base();
    c.unique_ids = tlv(0x81, &[8, 1]);
    t.eq(parse(&c), Err(ErrorKind::Der(DerError::BadBitString)), "bad unique ID bit string");
    // The unused bits of a unique identifier must be zero (X.690 11.2.1; review of PR
    // #123, P3); no trailing-zero rule, as it is not a named bit list.
    for (bits, ok, what) in [
        (&[0u8][..], true, "empty"),
        (&[0, 0xff], true, "8 bits"),
        (&[1, 0xfe], true, "7 bits, unused bit zero"),
        (&[1, 0xff], false, "7 bits, unused bit set"),
        (&[7, 0x80], true, "1 bit"),
        (&[7, 0x81], false, "1 bit, lowest unused bit set"),
        (&[7, 0x00], true, "1 zero bit"),
        (&[4, 0x12, 0x30], true, "12 bits, trailing zeros kept"),
        (&[4, 0x12, 0x38], false, "12 bits, an unused bit set"),
        (&[1], false, "unused bits without bytes"),
        (&[], false, "no unused-bits byte"),
    ] {
        for tag in [0x81u8, 0x82] {
            let mut c = Tbs::base();
            c.unique_ids = tlv(tag, bits);
            let want = if ok { Ok(()) } else { Err(ErrorKind::Der(DerError::BadBitString)) };
            t.eq(parse(&c), want, &alloc::format!("unique ID [{}] {}", tag & 3, what));
        }
    }
    // The other BIT STRINGs: the signature value and the subject key take whole bytes only.
    let mut c = Tbs::base();
    c.unique_ids = Vec::new();
    let mut der_ = c.der();
    let len = der_.len();
    der_[len - c.signature.len() - 1] = 1;
    t.eq(Certificate::parse(&der_).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "signature value with an unused bit");
    let mut c = Tbs::base();
    let mut point = Vec::from([1u8, 0x04]);
    point.extend_from_slice(&[0x11; 64]);
    c.spki = seq(&[&seq(&[&oid_tlv(&[0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01]), &oid_tlv(&[0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07])]), &tlv(0x03, &point)]);
    t.eq(parse(&c), Err(ErrorKind::Der(DerError::BadBitString)), "subjectPublicKey with an unused bit");
    let mut c = Tbs::base();
    c.serial = int(&[0]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "serial 0");
    c.serial = int(&[0xff]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "serial -1");
    c.serial = int(&[0x00, 0x01]);
    t.eq(parse(&c), Err(ErrorKind::Der(DerError::BadInteger)), "serial non-minimal");
    let mut s20 = alloc::vec![0x00, 0x80];
    s20.extend_from_slice(&[0x11; 19]);
    c.serial = int(&s20);
    t.eq(parse(&c), Ok(()), "serial of 20 bytes after the sign byte");
    let mut s21 = alloc::vec![0x7f];
    s21.extend_from_slice(&[0x11; 20]);
    c.serial = int(&s21);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "serial of 21 bytes");
    let mut c = Tbs::base();
    c.issuer = seq(&[]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "empty issuer");
    let mut c = Tbs::base();
    c.subject = seq(&[]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "empty subject without SAN");
    c.extensions = Some(alloc::vec![ext(SAN, false, &seq(&[&tlv(0x82, b"a.example")]))]);
    t.eq(kind_of(parse(&c)), Err("Malformed"), "empty subject, SAN not critical");
    c.extensions = Some(alloc::vec![ext(SAN, true, &seq(&[&tlv(0x82, b"a.example")]))]);
    t.eq(parse(&c), Ok(()), "empty subject, critical SAN");
    let mut c = Tbs::base();
    c.outer_algorithm = Some(cat(&[&[0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x03]]));
    t.eq(parse(&c), Err(ErrorKind::SignatureAlgorithmMismatch), "outer and inner algorithm differ");
    // Review of #123, finding 5: the same OID, only the parameters differ (RFC 5280
    // 4.1.1.2 requires the same algorithm identifier, so the encodings are compared).
    let null: &[u8] = &[0x05, 0x00];
    let rsa_null = seq(&[&alg(oid::SHA256_WITH_RSA, Some(null))]);
    let rsa_absent = seq(&[&alg(oid::SHA256_WITH_RSA, None)]);
    let pss32 = seq(&[&pss(Some(oid::SHA256), Some((oid::MGF1, oid::SHA256)), Some(32), false)]);
    let pss48 = seq(&[&pss(Some(oid::SHA256), Some((oid::MGF1, oid::SHA256)), Some(48), false)]);
    for (inner, outer, what) in [
        (&rsa_null, &rsa_absent, "inner NULL, outer absent parameters"),
        (&rsa_absent, &rsa_null, "inner absent, outer NULL parameters"),
        (&pss32, &pss48, "PSS salt 32 inside, 48 outside"),
    ] {
        let mut c = Tbs::base();
        c.algorithm = inner.clone();
        c.outer_algorithm = Some(outer.clone());
        t.eq(parse(&c), Err(ErrorKind::SignatureAlgorithmMismatch), what);
    }
    for (same, what) in [(&rsa_null, "NULL both sides"), (&rsa_absent, "absent both sides"), (&pss32, "same PSS parameters")] {
        let mut c = Tbs::base();
        c.algorithm = same.clone();
        t.eq(parse(&c), Ok(()), what);
    }
    let mut c = Tbs::base();
    c.validity = seq(&[&tlv(0x17, b"260101000000Z")]);
    t.eq(kind_of(parse(&c)), Err("Der"), "validity with one time");
    c.validity = seq(&[&tlv(0x17, b"260101000000Z"), &tlv(0x17, b"300101000000Z"), &tlv(0x17, b"300101000000Z")]);
    t.eq(parse(&c), Err(ErrorKind::Der(DerError::TrailingData)), "validity with three times");
    let mut d = Tbs::base().der();
    d.push(0);
    t.eq(Certificate::parse(&d).map(|_| ()), Err(ErrorKind::Der(DerError::TrailingData)), "byte after the certificate");
    let mut c = Tbs::base();
    c.spki = seq(&[&seq(&[&oid_tlv(oid::EC_PUBLIC_KEY), &oid_tlv(oid::SECP256R1)]), &tlv(0x03, &[1, 0x04])]);
    t.eq(parse(&c), Err(ErrorKind::Der(DerError::BadBitString)), "key bit string with unused bits");
    // A key or algorithm that is not accepted still parses; validation refuses it.
    let mut c = Tbs::base();
    c.spki = spki(&oid_tlv(&[0x2a, 0x86, 0x48, 0xce, 0x38, 0x04, 0x01]), &int(&[5]));
    let der = c.der();
    let parsed = Certificate::parse(&der);
    t.check(matches!(parsed.map(|c| c.public_key()), Ok(Err(ErrorKind::UnsupportedKeyAlgorithm))), "DSA key parses, kept as unsupported");
    let mut c = Tbs::base();
    c.algorithm = seq(&[&oid_tlv(oid::SHA1_WITH_RSA), &[0x05, 0x00]]);
    let der = c.der();
    t.check(matches!(Certificate::parse(&der).map(|c| c.signature_algorithm()), Ok(Err(ErrorKind::Sha1Signature))), "SHA-1 certificate parses, kept as refused");

    // ---- certificate size limit, at the limit and one past it
    for (target, want) in [(limits::MAX_CERTIFICATE_LEN, Ok(())), (limits::MAX_CERTIFICATE_LEN + 1, Err(ErrorKind::TooLarge(Limit::CertificateSize)))] {
        let mut c = Tbs::base();
        let base_len = {
            c.extensions = Some(alloc::vec![ext(&[0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xb2, 0x03], false, &[])]);
            c.der().len()
        };
        // Each padding byte adds one byte, except where a length field grows; search a
        // small window around the estimate for the exact size.
        let estimate = target - base_len;
        for pad in estimate.saturating_sub(16)..estimate + 16 {
            c.extensions = Some(alloc::vec![ext(&[0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xb2, 0x03], false, &alloc::vec![0x05; pad])]);
            if c.der().len() == target {
                break;
            }
        }
        let der = c.der();
        t.eq(der.len(), target, "padded certificate size");
        t.eq(Certificate::parse(&der).map(|_| ()), want, "certificate size limit");
    }

    // ---- names
    t.eq(check_name(&[]), Ok(true), "empty name");
    t.eq(check_name(&name(&["a", "b"])[2..]), Ok(false), "two RDNs");
    t.eq(check_name(&set(&[])), Err(ErrorKind::Malformed("empty relative distinguished name")), "empty RDN");
    let atv = |cn: &str| seq(&[&oid_tlv(&[0x55, 0x04, 0x03]), &utf8(cn)]);
    let (a, b) = (atv("a"), atv("b"));
    t.eq(check_name(&set(&[&a, &b])), Ok(false), "sorted multi-valued RDN");
    t.eq(kind_of(check_name(&set(&[&b, &a]))), Err("Malformed"), "unsorted multi-valued RDN");
    t.eq(check_name(&set(&[&a, &a])), Ok(false), "equal components");
    let short = seq(&[&oid_tlv(&[0x55, 0x04, 0x03]), &utf8("a")]);
    let long = seq(&[&oid_tlv(&[0x55, 0x04, 0x03]), &utf8("a\0")]);
    t.eq(kind_of(check_name(&set(&[&long, &short]))), Err("Malformed"), "SET OF ordered by encoding");
    t.eq(check_name(&set(&[&seq(&[&oid_tlv(&[0x55, 0x04, 0x03]), &utf8("a"), &utf8("b")])])), Err(ErrorKind::Der(DerError::TrailingData)), "two values in one attribute");
    t.eq(check_name(&set(&[&seq(&[&oid_tlv(&[0x55, 0x04, 0x03])])])), Err(ErrorKind::Der(DerError::Truncated)), "attribute without value");
    t.eq(check_name(&set(&[&seq(&[&oid_tlv(&[0x55, 0x84]), &utf8("a")])])), Err(ErrorKind::Der(DerError::BadOid)), "attribute with bad OID");
    let many = |n: usize| {
        let mut v = Vec::new();
        for _ in 0..n {
            v.extend_from_slice(&set(&[&a]));
        }
        v
    };
    t.eq(check_name(&many(limits::MAX_NAME_RDNS)), Ok(false), "RDN count at the limit");
    t.eq(check_name(&many(limits::MAX_NAME_RDNS + 1)), Err(ErrorKind::TooLarge(Limit::NameRdns)), "RDN count past the limit");
    let attrs = |n: usize| {
        let mut v = Vec::new();
        for _ in 0..n {
            v.extend_from_slice(&a);
        }
        tlv(0x31, &v)
    };
    t.eq(check_name(&attrs(limits::MAX_RDN_ATTRIBUTES)), Ok(false), "attributes at the limit");
    t.eq(check_name(&attrs(limits::MAX_RDN_ATTRIBUTES + 1)), Err(ErrorKind::TooLarge(Limit::RdnAttributes)), "attributes past the limit");

    // ---- extensions
    let bc = |content: &[&[u8]]| ext(BC, true, &seq(content));
    t.check(matches!(ext_parse(&[bc(&[&[0x01, 0x01, 0xff]])]).map(|e| e.basic_constraints), Ok(Some(BasicConstraints { ca: true, path_len: None }))), "cA TRUE");
    t.check(matches!(ext_parse(&[bc(&[])]).map(|e| e.basic_constraints), Ok(Some(BasicConstraints { ca: false, path_len: None }))), "empty basicConstraints");
    t.eq(kind_of(ext_parse(&[bc(&[&[0x01, 0x01, 0x00]])])), Err("Malformed"), "cA FALSE encoded");
    t.eq(kind_of(ext_parse(&[bc(&[&int(&[1])])])), Err("Malformed"), "pathLen without cA");
    t.check(matches!(ext_parse(&[bc(&[&[0x01, 0x01, 0xff], &int(&[0])])]).map(|e| e.basic_constraints), Ok(Some(BasicConstraints { ca: true, path_len: Some(0) }))), "pathLen 0");
    t.check(matches!(ext_parse(&[bc(&[&[0x01, 0x01, 0xff], &int(&[0x01, 0x2c])])]).map(|e| e.basic_constraints), Ok(Some(BasicConstraints { ca: true, path_len: Some(255) }))), "pathLen 300 clamped");
    t.eq(ext_parse(&[bc(&[&[0x01, 0x01, 0xff], &int(&[0xff])])]).map(|_| ()), Err(ErrorKind::Der(DerError::IntegerRange)), "negative pathLen");
    t.eq(kind_of(ext_parse(&[bc(&[&int(&[0]), &[0x01, 0x01, 0xff]])])), Err("Malformed"), "pathLen before cA");
    let ku = |bits: &[u8]| ext(KU, true, &tlv(0x03, bits));
    t.check(matches!(ext_parse(&[ku(&[7, 0x80])]).map(|e| e.key_usage), Ok(Some(1))), "keyUsage digitalSignature");
    t.check(matches!(ext_parse(&[ku(&[1, 0x06])]).map(|e| e.key_usage), Ok(Some(0b110_0000))), "keyUsage keyCertSign cRLSign");
    t.check(matches!(ext_parse(&[ku(&[7, 0x00, 0x80])]).map(|e| e.key_usage), Ok(Some(256))), "keyUsage decipherOnly");
    t.eq(kind_of(ext_parse(&[ku(&[0])])), Err("Malformed"), "keyUsage without bits");
    t.eq(kind_of(ext_parse(&[ku(&[6, 0x00, 0x40])])), Err("Malformed"), "keyUsage bit 9");
    // keyUsage is a named bit list: DER removes trailing zero bits (X.690 11.2.2) and the
    // unused bits are zero (11.2.1).
    t.eq(ext_parse(&[ku(&[6, 0x80])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "keyUsage with a trailing zero bit");
    t.eq(ext_parse(&[ku(&[0, 0x80])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "keyUsage with seven trailing zero bits");
    t.eq(ext_parse(&[ku(&[7, 0x80, 0x00])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "keyUsage with a trailing zero byte");
    t.eq(ext_parse(&[ku(&[7, 0x81])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "keyUsage with an unused bit set");
    t.eq(ext_parse(&[ku(&[8, 0x80])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadBitString)), "keyUsage with 8 unused bits");
    let eku = |oids: &[&[u8]]| {
        let list: Vec<Vec<u8>> = oids.iter().map(|o| oid_tlv(o)).collect();
        let refs: Vec<&[u8]> = list.iter().map(|o| o.as_slice()).collect();
        ext(EKU, false, &seq(&refs))
    };
    t.check(matches!(ext_parse(&[eku(&[oid::KP_SERVER_AUTH])]).map(|e| e.extended_key_usage.map(|u| (u.server_auth, u.any))), Ok(Some((true, false)))), "EKU serverAuth");
    t.check(matches!(ext_parse(&[eku(&[oid::ANY_EXTENDED_KEY_USAGE])]).map(|e| e.extended_key_usage.map(|u| (u.server_auth, u.any))), Ok(Some((false, true)))), "EKU any");
    t.eq(kind_of(ext_parse(&[eku(&[])])), Err("Malformed"), "empty EKU");
    let n_ekus = |n: usize| {
        let v: Vec<&[u8]> = (0..n).map(|_| oid::KP_SERVER_AUTH).collect();
        eku(&v)
    };
    t.eq(ext_parse(&[n_ekus(limits::MAX_EXTENDED_KEY_USAGES)]).map(|_| ()), Ok(()), "EKU entries at the limit");
    t.eq(ext_parse(&[n_ekus(limits::MAX_EXTENDED_KEY_USAGES + 1)]).map(|_| ()), Err(ErrorKind::TooLarge(Limit::ExtendedKeyUsages)), "EKU entries past the limit");
    let san = |entries: &[Vec<u8>]| {
        let refs: Vec<&[u8]> = entries.iter().map(|e| e.as_slice()).collect();
        ext(SAN, false, &seq(&refs))
    };
    t.eq(kind_of(ext_parse(&[san(&[])])), Err("Malformed"), "empty SAN");
    t.eq(kind_of(ext_parse(&[san(&[tlv(0x89, b"x")])])), Err("Malformed"), "GeneralName [9]");
    t.eq(kind_of(ext_parse(&[san(&[tlv(0x82, b"a"), tlv(0xa2, b"")])])), Err("Malformed"), "constructed dNSName");
    t.eq(ext_parse(&[san(&[tlv(0xa4, &seq(&[&set(&[])]))])]).map(|_| ()), Err(ErrorKind::Malformed("empty relative distinguished name")), "bad directoryName");
    t.eq(ext_parse(&[san(&[tlv(0xa4, &name(&["x"]))])]).map(|_| ()), Ok(()), "directoryName");
    t.eq(ext_parse(&[san(&[tlv(0x88, &[0x2a, 0x80])])]).map(|_| ()), Err(ErrorKind::Der(DerError::BadOid)), "bad registeredID");
    // Every GeneralName form is checked when parsing (review of PR #123, P2): a malformed
    // entry refuses the certificate, also next to a well-formed dNSName.
    let gn = |entry: Vec<u8>| ext_parse(&[san(&[tlv(0x82, b"www.example.test"), entry])]).map(|_| ());
    let other_name = |value: &[u8]| tlv(0xa0, &cat(&[&oid_tlv(&[0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xb2, 0x03, 0x07]), value]));
    t.eq(gn(other_name(&tlv(0xa0, &utf8("x")))), Ok(()), "otherName");
    t.eq(kind_of(gn(tlv(0xa0, b""))), Err("Der"), "otherName empty");
    t.eq(kind_of(gn(other_name(b""))), Err("Der"), "otherName without value");
    t.eq(kind_of(gn(other_name(&tlv(0xa0, b"")))), Err("Der"), "otherName with an empty [0]");
    t.eq(kind_of(gn(other_name(&tlv(0xa0, &cat(&[&utf8("x"), &utf8("y")]))))), Err("Der"), "otherName with two values");
    t.eq(kind_of(gn(other_name(&cat(&[&tlv(0xa0, &utf8("x")), &[0x05, 0x00]])))), Err("Der"), "otherName with trailing data");
    t.eq(gn(tlv(0x81, b"user@example.test")), Ok(()), "rfc822Name");
    for (bad, what) in [(&b""[..], "empty"), (b"example.test", "without @"), (b"@example.test", "empty local part"), (b"user@", "empty domain"), (b"a@b@c", "two @"), (b"us er@example.test", "space"), (b"user@exa\x01mple", "control byte"), (b"\xc3\xa9@example.test", "non-ASCII")] {
        t.eq(gn(tlv(0x81, bad)), Err(ErrorKind::Malformed("subjectAltName rfc822Name")), &alloc::format!("rfc822Name {}", what));
    }
    // Refused by decision (D-115, owners' answer to question 189: (c), keep refusing;
    // the maintainer rated it a defect, review of PR #123, P2): a quoted local part that
    // contains a space or an `@`, valid as an RFC 2821 Mailbox, is a malformed
    // rfc822Name, and the whole certificate is refused even though its dNSName matches
    // the host. A quoted local part without either passes the check, as before.
    let host = sloptls::ServerName::parse(b"www.example.test").unwrap_or(sloptls::ServerName::Ipv4([0; 4]));
    for (mailbox, refused) in [(&br#""john smith"@example.org"#[..], true), (br#""john@home"@example.org"#, true), (br#""john"@example.org"#, false), (b"john.smith@example.org", false)] {
        let what = alloc::format!("rfc822Name {} next to a matching dNSName", core::str::from_utf8(mailbox).unwrap_or("?"));
        let names = cat(&[&tlv(0x82, b"www.example.test"), &tlv(0x81, mailbox)]);
        t.eq(sloptls::host::matches(&names, &host), Ok(true), &alloc::format!("{}: the dNSName matches", what));
        let mut leaf = Tbs::base();
        leaf.extensions = Some(alloc::vec![ext(SAN, false, &seq(&[&names]))]);
        let want = if refused { Err(ErrorKind::Malformed("subjectAltName rfc822Name")) } else { Ok(()) };
        t.eq(parse(&leaf), want, &alloc::format!("{}: certificate {}", what, if refused { "refused by decision" } else { "accepted" }));
    }
    for good in [&b"example.test"[..], b"*.example.test", b"*.test", b"xn--bcher-kva.example", b"192.0.2.1", b"A-1.Example.TEST", b"a"] {
        t.eq(gn(tlv(0x82, good)), Ok(()), &alloc::format!("dNSName {:?}", core::str::from_utf8(good)));
    }
    let long_label = [b'a'; 64];
    let mut long_name = Vec::new();
    for _ in 0..63 {
        long_name.extend_from_slice(b"abc.");
    }
    long_name.extend_from_slice(b"a");
    t.eq(long_name.len(), 253, "253-byte name");
    t.eq(gn(tlv(0x82, &long_name)), Ok(()), "dNSName of 253 bytes");
    long_name.insert(0, b'b');
    t.eq(gn(tlv(0x82, &long_name)), Err(ErrorKind::Malformed("subjectAltName dNSName")), "dNSName of 254 bytes");
    t.eq(gn(tlv(0x82, &long_label[..63])), Ok(()), "dNSName label of 63 bytes");
    for (bad, what) in [(&b""[..], "empty"), (b" ", "a space"), (b"example.test.", "trailing dot"), (b".example.test", "leading dot"), (b"a..b", "empty label"), (b"w*.example.test", "partial wildcard"), (b"*", "bare wildcard"), (b"*.*.example.test", "two wildcards"), (b"a.*.example.test", "inner wildcard"), (b"*.", "wildcard without labels"), (b"-a.example", "leading hyphen"), (b"a-.example", "trailing hyphen"), (b"a_b.example", "underscore"), (b"exa\x00mple.test", "NUL"), (b"b\xc3\xbccher.example", "non-ASCII"), (&long_label[..], "label of 64 bytes")] {
        t.eq(gn(tlv(0x82, bad)), Err(ErrorKind::Malformed("subjectAltName dNSName")), &alloc::format!("dNSName {}", what));
    }
    t.eq(gn(tlv(0xa3, &seq(&[]))), Ok(()), "x400Address with built-in standard attributes");
    t.eq(gn(tlv(0xa3, &cat(&[&seq(&[]), &seq(&[]), &set(&[])]))), Ok(()), "x400Address with all components");
    t.eq(kind_of(gn(tlv(0xa3, b""))), Err("Der"), "x400Address empty");
    t.eq(kind_of(gn(tlv(0xa3, &set(&[])))), Err("Der"), "x400Address without its SEQUENCE");
    t.eq(kind_of(gn(tlv(0xa3, &cat(&[&seq(&[]), &set(&[]), &seq(&[])])))), Err("Der"), "x400Address components out of order");
    t.eq(gn(tlv(0xa4, &name(&["x"]))), Ok(()), "directoryName next to a dNSName");
    t.eq(gn(tlv(0xa4, &seq(&[]))), Err(ErrorKind::Malformed("subjectAltName directoryName empty")), "directoryName empty Name");
    t.eq(kind_of(gn(tlv(0xa4, b""))), Err("Der"), "directoryName without a Name");
    t.eq(kind_of(gn(tlv(0xa4, &cat(&[&name(&["x"]), &name(&["y"])])))), Err("Der"), "directoryName with two Names");
    t.eq(gn(tlv(0xa5, &tlv(0xa1, &utf8("party")))), Ok(()), "ediPartyName");
    t.eq(gn(tlv(0xa5, &cat(&[&tlv(0xa0, &tlv(0x13, b"assigner")), &tlv(0xa1, &tlv(0x1e, &[0, 0x41]))]))), Ok(()), "ediPartyName with nameAssigner");
    t.eq(kind_of(gn(tlv(0xa5, b""))), Err("Der"), "ediPartyName empty");
    t.eq(kind_of(gn(tlv(0xa5, &tlv(0xa0, &utf8("assigner"))))), Err("Der"), "ediPartyName without partyName");
    t.eq(gn(tlv(0xa5, &tlv(0xa1, &utf8("")))), Err(ErrorKind::Malformed("subjectAltName ediPartyName")), "ediPartyName empty string");
    t.eq(gn(tlv(0xa5, &tlv(0xa1, &tlv(0x16, b"ia5")))), Err(ErrorKind::Malformed("subjectAltName ediPartyName")), "ediPartyName IA5String is not a DirectoryString");
    t.eq(gn(tlv(0x86, b"https://www.example.test/")), Ok(()), "URI");
    t.eq(gn(tlv(0x86, b"urn:isbn:0451450523")), Ok(()), "URN");
    for (bad, what) in [(&b""[..], "empty"), (b"www.example.test/", "relative"), (b"https:", "no scheme-specific part"), (b":x", "empty scheme"), (b"1http:x", "scheme starts with a digit"), (b"ht_tp:x", "underscore in the scheme"), (b"https://a b", "space"), (b"https://\xc3\xa9", "non-ASCII")] {
        t.eq(gn(tlv(0x86, bad)), Err(ErrorKind::Malformed("subjectAltName uniformResourceIdentifier")), &alloc::format!("URI {}", what));
    }
    t.eq(gn(tlv(0x87, &[192, 0, 2, 1])), Ok(()), "iPAddress IPv4");
    t.eq(gn(tlv(0x87, &[0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1])), Ok(()), "iPAddress IPv6");
    for n in [0usize, 1, 3, 5, 8, 15, 17, 32] {
        t.eq(gn(tlv(0x87, &alloc::vec![1u8; n])), Err(ErrorKind::Malformed("subjectAltName iPAddress not 4 or 16 bytes")), &alloc::format!("iPAddress of {} bytes", n));
    }
    t.eq(gn(tlv(0x88, &[0x2a, 0x03])), Ok(()), "registeredID");
    t.eq(gn(tlv(0x88, b"")), Err(ErrorKind::Der(DerError::BadOid)), "registeredID empty");
    for tag in [0x80u8, 0xa1, 0xa2, 0x83, 0x84, 0x85, 0xa6, 0xa7, 0xa8, 0x89, 0x8a] {
        t.eq(gn(tlv(tag, b"x")), Err(ErrorKind::Malformed("subjectAltName GeneralName tag")), &alloc::format!("GeneralName tag {:#x}", tag));
    }
    let n_sans = |n: usize| (0..n).map(|_| tlv(0x82, b"a.example")).collect::<Vec<_>>();
    t.eq(ext_parse(&[san(&n_sans(limits::MAX_SUBJECT_ALT_NAMES))]).map(|_| ()), Ok(()), "SAN entries at the limit");
    t.eq(ext_parse(&[san(&n_sans(limits::MAX_SUBJECT_ALT_NAMES + 1))]).map(|_| ()), Err(ErrorKind::TooLarge(Limit::SubjectAltNames)), "SAN entries past the limit");
    t.eq(ext_parse(&[ku(&[7, 0x80]), ku(&[7, 0x80])]).map(|_| ()), Err(ErrorKind::DuplicateExtension), "duplicate keyUsage");
    let unknown = |i: u8, critical: bool| ext(&[0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xb2, 0x03, i], critical, &[0x05, 0x00]);
    t.eq(ext_parse(&[unknown(1, false), unknown(1, false)]).map(|_| ()), Err(ErrorKind::DuplicateExtension), "duplicate unknown extension");
    t.check(matches!(ext_parse(&[unknown(1, false)]).map(|e| e.unknown_critical), Ok(false)), "unknown non-critical ignored");
    t.check(matches!(ext_parse(&[unknown(1, true)]).map(|e| e.unknown_critical), Ok(true)), "unknown critical flagged");
    let n_ext = |n: usize| (0..n).map(|i| unknown(i as u8, false)).collect::<Vec<_>>();
    t.eq(ext_parse(&n_ext(limits::MAX_EXTENSIONS)).map(|_| ()), Ok(()), "extensions at the limit");
    t.eq(ext_parse(&n_ext(limits::MAX_EXTENSIONS + 1)).map(|_| ()), Err(ErrorKind::TooLarge(Limit::Extensions)), "extensions past the limit");
    t.eq(kind_of(extensions::parse(&seq(&[]))), Err("Malformed"), "empty extensions");
    t.eq(kind_of(ext_parse(&[seq(&[&oid_tlv(KU), &[0x01, 0x01, 0x00], &tlv(0x04, &tlv(0x03, &[7, 0x80]))])])), Err("Malformed"), "critical FALSE encoded");
    t.eq(ext_parse(&[seq(&[&oid_tlv(KU), &tlv(0x04, &tlv(0x03, &[7, 0x80])), &[0x05, 0x00]])]).map(|_| ()), Err(ErrorKind::Der(DerError::TrailingData)), "extension with extra field");
    t.eq(ext_parse(&[ext(KU, true, &cat(&[&tlv(0x03, &[7, 0x80]), &[0x05, 0x00]]))]).map(|_| ()), Err(ErrorKind::Der(DerError::TrailingData)), "extension value with trailing data");
    t.check(matches!(ext_parse(&[ext(&[0x55, 0x1d, 0x1e], true, &seq(&[]))]).map(|e| e.name_constraints), Ok(true)), "nameConstraints flagged");
    for (o, critical) in [(&[0x55, 0x1d, 0x24][..], true), (&[0x55, 0x1d, 0x21][..], false), (&[0x55, 0x1d, 0x36][..], true), (&[0x55, 0x1d, 0x20][..], true)] {
        t.check(matches!(ext_parse(&[ext(o, critical, &seq(&[]))]).map(|e| e.policy_processing), Ok(true)), "policy extension flagged");
    }
    t.check(matches!(ext_parse(&[ext(&[0x55, 0x1d, 0x20], false, &seq(&[]))]).map(|e| e.policy_processing), Ok(false)), "non-critical certificatePolicies ignored");

    // ---- signature algorithms (RFC 4055, 5758, 8410; D-110 answer 5)
    let null: &[u8] = &[0x05, 0x00];
    t.eq(algorithm_of(&alg(oid::SHA256_WITH_RSA, Some(null))), Ok(SignatureAlgorithm::RsaPkcs1(Hash::Sha256)), "sha256WithRSA NULL");
    t.eq(algorithm_of(&alg(oid::SHA384_WITH_RSA, None)), Ok(SignatureAlgorithm::RsaPkcs1(Hash::Sha384)), "sha384WithRSA absent");
    t.eq(algorithm_of(&alg(oid::SHA512_WITH_RSA, Some(null))), Ok(SignatureAlgorithm::RsaPkcs1(Hash::Sha512)), "sha512WithRSA");
    t.eq(algorithm_of(&alg(oid::SHA256_WITH_RSA, Some(&[0x05, 0x01, 0x00]))), Err(ErrorKind::Der(DerError::BadNull)), "NULL with content");
    t.eq(kind_of(algorithm_of(&alg(oid::SHA256_WITH_RSA, Some(&int(&[0]))))), Err("Malformed"), "RSA with INTEGER parameters");
    t.eq(algorithm_of(&alg(oid::ECDSA_WITH_SHA256, None)), Ok(SignatureAlgorithm::EcdsaSha256), "ecdsa-with-SHA256");
    t.eq(algorithm_of(&alg(oid::ECDSA_WITH_SHA384, None)), Ok(SignatureAlgorithm::EcdsaSha384), "ecdsa-with-SHA384");
    t.eq(kind_of(algorithm_of(&alg(oid::ECDSA_WITH_SHA256, Some(null)))), Err("Malformed"), "ECDSA with NULL");
    t.eq(algorithm_of(&alg(oid::ED25519, None)), Ok(SignatureAlgorithm::Ed25519), "Ed25519");
    t.eq(kind_of(algorithm_of(&alg(oid::ED25519, Some(null)))), Err("Malformed"), "Ed25519 with NULL");
    t.eq(algorithm_of(&alg(oid::SHA1_WITH_RSA, Some(null))), Err(ErrorKind::Sha1Signature), "sha1WithRSA");
    t.eq(algorithm_of(&alg(oid::ECDSA_WITH_SHA1, None)), Err(ErrorKind::Sha1Signature), "ecdsa-with-SHA1");
    t.eq(algorithm_of(&alg(&[0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x04], Some(null))), Err(ErrorKind::UnsupportedSignatureAlgorithm), "md5WithRSA");
    t.eq(algorithm_of(&alg(&[0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0e], Some(null))), Err(ErrorKind::UnsupportedSignatureAlgorithm), "sha224WithRSA");
    t.eq(algorithm_of(&alg(&[0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x04], None)), Err(ErrorKind::UnsupportedSignatureAlgorithm), "ecdsa-with-SHA512");
    t.eq(algorithm_of(&alg(&[0x2b, 0x65, 0x71], None)), Err(ErrorKind::UnsupportedSignatureAlgorithm), "Ed448");
    t.eq(algorithm_of(&alg(oid::SHA256_WITH_RSA, Some(null))[..3]).map(|_| ()), Err(ErrorKind::Der(DerError::Truncated)), "cut OID");
    let mgf = Some((oid::MGF1, oid::SHA256));
    t.eq(algorithm_of(&pss(Some(oid::SHA256), mgf, Some(32), false)), Ok(SignatureAlgorithm::RsaPss(Hash::Sha256)), "PSS SHA-256");
    t.eq(algorithm_of(&pss(Some(oid::SHA384), Some((oid::MGF1, oid::SHA384)), Some(48), false)), Ok(SignatureAlgorithm::RsaPss(Hash::Sha384)), "PSS SHA-384");
    t.eq(algorithm_of(&pss(Some(oid::SHA512), Some((oid::MGF1, oid::SHA512)), Some(64), false)), Ok(SignatureAlgorithm::RsaPss(Hash::Sha512)), "PSS SHA-512");
    t.eq(algorithm_of(&pss(None, mgf, Some(32), false)), Err(ErrorKind::Sha1Signature), "PSS default hash SHA-1");
    t.eq(algorithm_of(&pss(Some(oid::SHA1), Some((oid::MGF1, oid::SHA1)), Some(20), false)), Err(ErrorKind::Sha1Signature), "PSS SHA-1");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), None, Some(32), false)), Err(ErrorKind::PssParameters), "PSS default MGF");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), Some((oid::MGF1, oid::SHA512)), Some(32), false)), Err(ErrorKind::PssParameters), "PSS MGF1 other hash");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), Some((oid::SHA256, oid::SHA256)), Some(32), false)), Err(ErrorKind::PssParameters), "PSS mask not MGF1");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), mgf, None, false)), Err(ErrorKind::PssParameters), "PSS default salt 20");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), mgf, Some(20), false)), Err(ErrorKind::PssParameters), "PSS salt 20");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), mgf, Some(33), false)), Err(ErrorKind::PssParameters), "PSS salt 33");
    t.eq(algorithm_of(&pss(Some(oid::SHA256), mgf, Some(32), true)), Err(ErrorKind::PssParameters), "PSS trailerField");
    t.eq(kind_of(algorithm_of(&alg(oid::RSASSA_PSS, None))), Err("Malformed"), "PSS without parameters");
    t.eq(kind_of(algorithm_of(&alg(oid::RSASSA_PSS, Some(null)))), Err("Malformed"), "PSS with NULL");

    // ---- public keys and the key policy (D-110 answers 1, 2, 6)
    let rsa_alg = alg(oid::RSA_ENCRYPTION, Some(null));
    let key = |bits: usize, e: &[u8]| spki(&rsa_alg, &rsa_key(&modulus(bits), e));
    let policy = |s: &[u8]| public_key(s).and_then(|k| k.check_policy());
    t.eq(policy(&key(2048, &[1, 0, 1])), Ok(()), "RSA 2048");
    t.eq(policy(&key(4096, &[1, 0, 1])), Ok(()), "RSA 4096");
    t.eq(policy(&key(3000, &[1, 0, 1])), Ok(()), "RSA 3000");
    t.eq(policy(&key(2047, &[1, 0, 1])), Err(ErrorKind::RsaKeyTooSmall), "RSA 2047");
    t.eq(policy(&key(1024, &[1, 0, 1])), Err(ErrorKind::RsaKeyTooSmall), "RSA 1024");
    t.eq(policy(&key(4097, &[1, 0, 1])), Err(ErrorKind::RsaKeyTooLarge), "RSA 4097");
    t.eq(policy(&key(16384, &[1, 0, 1])), Err(ErrorKind::RsaKeyTooLarge), "RSA 16384");
    t.eq(policy(&key(16392, &[1, 0, 1])), Err(ErrorKind::RsaKeyTooLarge), "RSA over the parse limit");
    t.eq(policy(&key(2048, &[3])), Err(ErrorKind::RsaExponent), "RSA e = 3");
    t.eq(policy(&key(2048, &[1, 0, 3])), Err(ErrorKind::RsaExponent), "RSA e = 65539");
    t.eq(policy(&key(2048, &[1, 0, 0, 1])), Err(ErrorKind::RsaExponent), "RSA e = 2^24+1");
    t.eq(public_key(&key(2048, &[0])).map(|_| ()), Err(ErrorKind::Malformed("RSA public key")), "RSA e = 0");
    t.eq(public_key(&spki(&rsa_alg, &rsa_key(&[0x80], &[1, 0, 1]))).map(|_| ()), Err(ErrorKind::Der(DerError::IntegerRange)), "negative modulus");
    t.eq(public_key(&spki(&alg(oid::RSA_ENCRYPTION, None), &rsa_key(&modulus(2048), &[1, 0, 1]))).map(|_| ()), Err(ErrorKind::Malformed("rsaEncryption parameters")), "rsaEncryption without NULL");
    t.eq(public_key(&spki(&rsa_alg, &cat(&[&rsa_key(&modulus(2048), &[1, 0, 1]), &[0]]))).map(|_| ()), Err(ErrorKind::Malformed("RSA public key")), "RSA key with trailing byte");
    let ec_alg = |curve: &[u8]| alg(oid::EC_PUBLIC_KEY, Some(&oid_tlv(curve)));
    let point = |first: u8, n: usize| {
        let mut p = alloc::vec![0x22u8; n];
        p[0] = first;
        p
    };
    t.check(matches!(public_key(&spki(&ec_alg(oid::SECP256R1), &point(4, 65))), Ok(PublicKey::P256(_))), "P-256 key");
    t.check(matches!(public_key(&spki(&ec_alg(oid::SECP384R1), &point(4, 97))), Ok(PublicKey::P384(_))), "P-384 key");
    t.eq(public_key(&spki(&ec_alg(oid::SECP256R1), &point(2, 33))).map(|_| ()), Err(ErrorKind::CompressedPoint), "compressed P-256 (02)");
    t.eq(public_key(&spki(&ec_alg(oid::SECP384R1), &point(3, 49))).map(|_| ()), Err(ErrorKind::CompressedPoint), "compressed P-384 (03)");
    t.eq(public_key(&spki(&ec_alg(oid::SECP256R1), &point(4, 66))).map(|_| ()), Err(ErrorKind::Malformed("EC public key")), "P-256 point too long");
    t.eq(public_key(&spki(&ec_alg(oid::SECP256R1), &point(4, 97))).map(|_| ()), Err(ErrorKind::Malformed("EC public key")), "P-384 length under P-256");
    t.eq(public_key(&spki(&ec_alg(oid::SECP256R1), &point(6, 65))).map(|_| ()), Err(ErrorKind::Malformed("EC public key")), "hybrid point form");
    t.eq(public_key(&spki(&ec_alg(&[0x2b, 0x81, 0x04, 0x00, 0x23]), &point(4, 133))).map(|_| ()), Err(ErrorKind::UnsupportedCurve), "P-521");
    t.eq(public_key(&spki(&alg(oid::EC_PUBLIC_KEY, Some(&seq(&[&int(&[1])]))), &point(4, 65))).map(|_| ()), Err(ErrorKind::UnsupportedCurve), "specifiedCurve");
    t.eq(public_key(&spki(&alg(oid::EC_PUBLIC_KEY, Some(null)), &point(4, 65))).map(|_| ()), Err(ErrorKind::UnsupportedCurve), "implicitCurve");
    t.eq(public_key(&spki(&alg(oid::EC_PUBLIC_KEY, None), &point(4, 65))).map(|_| ()), Err(ErrorKind::Malformed("EC parameters missing")), "EC without parameters");
    t.check(matches!(public_key(&spki(&alg(oid::ED25519, None), &[7; 32])), Ok(PublicKey::Ed25519(_))), "Ed25519 key");
    t.eq(public_key(&spki(&alg(oid::ED25519, None), &[7; 31])).map(|_| ()), Err(ErrorKind::Malformed("Ed25519 public key")), "Ed25519 key 31 bytes");
    t.eq(public_key(&spki(&alg(oid::ED25519, Some(null)), &[7; 32])).map(|_| ()), Err(ErrorKind::Malformed("algorithm parameters")), "Ed25519 key with NULL");
    t.eq(public_key(&spki(&alg(&[0x2b, 0x65, 0x71], None), &[7; 57])).map(|_| ()), Err(ErrorKind::UnsupportedKeyAlgorithm), "Ed448 key");
    t.eq(public_key(&spki(&alg(oid::RSASSA_PSS, None), &rsa_key(&modulus(2048), &[1, 0, 1]))).map(|_| ()), Err(ErrorKind::UnsupportedKeyAlgorithm), "RSASSA-PSS key (D-115)");
    // slopcrypto's key checks (verify::check_key), review of #123 finding 9: an even
    // modulus can never verify anything and is refused before use.
    let odd = modulus(2048);
    let mut even = odd.clone();
    if let Some(last) = even.last_mut() {
        *last &= 0xfe;
    }
    let check = |m: &[u8]| check_key(&PublicKey::Rsa { modulus: der::unsigned_integer(m).unwrap_or(&[]), exponent: &[1, 0, 1] });
    t.eq(check(&odd), Ok(()), "RSA key with an odd modulus usable");
    t.eq(check(&even), Err(ErrorKind::InvalidPublicKey), "RSA key with an even modulus refused by slopcrypto");
    t.eq(check_key(&PublicKey::Rsa { modulus: &[0xc5; 256], exponent: &[3] }), Err(ErrorKind::InvalidPublicKey), "RSA exponent 3 refused by slopcrypto too");
    let mut off_curve = [0x22u8; 65];
    off_curve[0] = 4;
    t.eq(check_key(&PublicKey::P256(&off_curve)), Err(ErrorKind::InvalidPublicKey), "off-curve P-256 key");
    t.eq(check_key(&PublicKey::Ed25519(&[7; 32])), Ok(()), "Ed25519 keys are not checked apart from a signature");
    t.eq(algorithm::bit_length(&[0x01, 0]), 9, "bit length");
    t.eq(algorithm::bit_length(&[]), 0, "bit length of nothing");

    // ---- ECDSA-Sig-Value conversion (RFC 5480 2.2)
    let mut out = [0u8; 64];
    let sig = |r: &[u8], s: &[u8]| seq(&[&int(r), &int(s)]);
    t.eq(ecdsa_signature(&sig(&[1], &[2]), 32, &mut out), Ok(()), "small r, s");
    t.check(out[31] == 1 && out[63] == 2 && out[..31].iter().all(|&b| b == 0), "left padded");
    let mut r32 = alloc::vec![0x00];
    r32.extend_from_slice(&[0xff; 32]);
    t.eq(ecdsa_signature(&sig(&r32, &[2]), 32, &mut out), Ok(()), "r of 32 bytes with sign byte");
    t.check(out[..32].iter().all(|&b| b == 0xff), "sign byte removed");
    let mut r33 = alloc::vec![0x01];
    r33.extend_from_slice(&[0; 32]);
    t.eq(ecdsa_signature(&sig(&r33, &[2]), 32, &mut out), Err(ErrorKind::BadSignature), "r of 33 bytes");
    t.eq(ecdsa_signature(&sig(&[0x80], &[2]), 32, &mut out), Err(ErrorKind::BadSignature), "negative r");
    t.eq(ecdsa_signature(&sig(&[0x00, 0x01], &[2]), 32, &mut out), Err(ErrorKind::BadSignature), "non-minimal r");
    t.eq(ecdsa_signature(&cat(&[&sig(&[1], &[2]), &[0]]), 32, &mut out), Err(ErrorKind::BadSignature), "trailing byte");
    t.eq(ecdsa_signature(&seq(&[&int(&[1]), &int(&[2]), &int(&[3])]), 32, &mut out), Err(ErrorKind::BadSignature), "three integers");
    t.eq(ecdsa_signature(&seq(&[&int(&[1])]), 32, &mut out), Err(ErrorKind::BadSignature), "one integer");
    t.eq(ecdsa_signature(&sig(&[0], &[0]), 32, &mut out), Ok(()), "zero converts (slopcrypto refuses it)");
    let mut out96 = [0u8; 96];
    let mut r48 = alloc::vec![0x00];
    r48.extend_from_slice(&[0xee; 48]);
    t.eq(ecdsa_signature(&sig(&r48, &r48), 48, &mut out96), Ok(()), "P-384 widths");
    t.eq(ecdsa_signature(&sig(&[1], &[2]), 48, &mut out), Err(ErrorKind::CryptoFailure), "output size mismatch");
}
