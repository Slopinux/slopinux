//! The trust-anchor file parser (PEM, RFC 7468) and strict base64 (RFC 4648).

use alloc::string::String;
use alloc::vec::Vec;

use sloptls::anchors::base64_decode;
use sloptls::der::DerError;
use sloptls::error::{ErrorKind, Limit};
use sloptls::limits::{MAX_ANCHORS, MAX_ANCHOR_FILE};
use sloptls::{AnchorError, AnchorErrorKind, SkippedAnchor, TrustAnchors};

use crate::support::{cert, int, Tally, Tbs};

const B64: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

pub fn base64(data: &[u8]) -> String {
    let mut out = String::new();
    for chunk in data.chunks(3) {
        let b = [chunk[0], *chunk.get(1).unwrap_or(&0), *chunk.get(2).unwrap_or(&0)];
        let n = (u32::from(b[0]) << 16) | (u32::from(b[1]) << 8) | u32::from(b[2]);
        for i in 0..4 {
            if i <= chunk.len() {
                out.push(B64[(n >> (18 - 6 * i) & 63) as usize] as char);
            } else {
                out.push('=');
            }
        }
    }
    out
}

/// One PEM block with 64-character lines and the given line ending.
pub fn pem(label: &str, der: &[u8], eol: &str) -> String {
    let text = base64(der);
    let mut out = alloc::format!("-----BEGIN {}-----{}", label, eol);
    for chunk in text.as_bytes().chunks(64) {
        out.push_str(core::str::from_utf8(chunk).unwrap_or(""));
        out.push_str(eol);
    }
    out.push_str(&alloc::format!("-----END {}-----{}", label, eol));
    out
}

/// The number of anchors and the skipped blocks.
type Loaded = Result<(usize, Vec<SkippedAnchor>), AnchorError>;

fn load(text: &str) -> Loaded {
    TrustAnchors::from_pem(text.as_bytes()).map(|loaded| {
        let (anchors, skipped) = loaded.into_parts();
        (anchors.len(), skipped)
    })
}

fn ok(n: usize) -> Loaded {
    Ok((n, Vec::new()))
}

fn ok_skipping(n: usize, skipped: &[(usize, ErrorKind)]) -> Loaded {
    Ok((n, skipped.iter().map(|&(line, kind)| SkippedAnchor { line, kind }).collect()))
}

fn err(kind: AnchorErrorKind, line: usize) -> Loaded {
    Err(AnchorError { kind, line })
}

pub fn run(t: &mut Tally) {
    // ---- base64
    t.eq(base64_decode(b"TWFu"), Some(Vec::from(&b"Man"[..])), "base64 Man");
    t.eq(base64_decode(b"TWE="), Some(Vec::from(&b"Ma"[..])), "base64 one pad");
    t.eq(base64_decode(b"TQ=="), Some(Vec::from(&b"M"[..])), "base64 two pads");
    t.eq(base64_decode(b""), None, "base64 empty");
    t.eq(base64_decode(b"TWF"), None, "base64 not a multiple of 4");
    t.eq(base64_decode(b"TWF="), None, "base64 non-zero pad bits (one pad)");
    t.eq(base64_decode(b"TR=="), None, "base64 non-zero pad bits (two pads)");
    t.eq(base64_decode(b"T==="), None, "base64 three pads");
    t.eq(base64_decode(b"===="), None, "base64 all pads");
    t.eq(base64_decode(b"TQ==TWFu"), None, "base64 pad in the middle");
    t.eq(base64_decode(b"TW=u"), None, "base64 pad inside a group");
    t.eq(base64_decode(b"TW-u"), None, "base64 URL alphabet");
    t.eq(base64_decode(b"TW u"), None, "base64 blank");
    let all: Vec<u8> = (0..=255u8).collect();
    t.eq(base64_decode(base64(&all).as_bytes()), Some(all.clone()), "base64 round trip of every byte");

    // ---- PEM files
    let root = cert("root");
    let inter = cert("inter");
    let one = pem("CERTIFICATE", &root, "\n");
    // Lines of one block: BEGIN, the base64 lines, END.
    let n = one.lines().count();
    t.eq(load(&one), ok(1), "one certificate");
    let two = alloc::format!("Root A\n{}\nexplanatory text\n\n{}trailing words", one, pem("CERTIFICATE", &inter, "\n"));
    t.eq(load(&two), ok(2), "two certificates with text around them");
    t.eq(load(&pem("CERTIFICATE", &root, "\r\n")), ok(1), "CRLF line endings");
    t.eq(load(one.trim_end()), ok(1), "no final newline");
    match TrustAnchors::from_pem(two.as_bytes()).map(|l| l.into_parts()) {
        Ok((a, _)) => {
            t.eq(a.get(0), Some(&root[..]), "first anchor bytes");
            t.eq(a.get(1), Some(&inter[..]), "second anchor bytes");
            t.eq(a.get(2), None, "no third anchor");
        }
        Err(e) => t.check(false, &alloc::format!("two certificates: {:?}", e)),
    }
    t.eq(load(""), err(AnchorErrorKind::NoCertificates, 0), "empty file");
    t.eq(load("just text\nno blocks\n"), err(AnchorErrorKind::NoCertificates, 0), "text only");
    let key = pem("PRIVATE KEY", &root, "\n");
    t.eq(load(&alloc::format!("{}{}", one, key)), err(AnchorErrorKind::PrivateKey, n + 1), "private key block");
    t.eq(load(&pem("RSA PRIVATE KEY", &root, "\n")), err(AnchorErrorKind::PrivateKey, 1), "RSA private key block");
    t.eq(load(&pem("ENCRYPTED PRIVATE KEY", &root, "\n")), err(AnchorErrorKind::PrivateKey, 1), "encrypted private key block");
    t.eq(load(&pem("PUBLIC KEY", &root, "\n")), err(AnchorErrorKind::UnexpectedLabel, 1), "public key block");
    t.eq(load(&pem("TRUSTED CERTIFICATE", &root, "\n")), err(AnchorErrorKind::UnexpectedLabel, 1), "OpenSSL trusted certificate");
    t.eq(load(&pem("X509 CRL", &root, "\n")), err(AnchorErrorKind::UnexpectedLabel, 1), "CRL block");
    t.eq(load(&one.replace("-----END CERTIFICATE-----", "-----END X509 CRL-----")), err(AnchorErrorKind::LabelMismatch, n), "END label differs");
    t.eq(load("-----END CERTIFICATE-----\n"), err(AnchorErrorKind::EndWithoutBegin, 1), "END without BEGIN");
    t.eq(load(&alloc::format!("-----BEGIN CERTIFICATE-----\n{}", one)), err(AnchorErrorKind::BeginInsideBlock, 2), "BEGIN inside a block");
    t.eq(load(&one.replace("-----END CERTIFICATE-----\n", "")), err(AnchorErrorKind::Unterminated, 1), "no END line");
    // Outside a block a malformed BEGIN line is text (RFC 7468 section 2), so the block's
    // lines are text too and its well-formed END line has no BEGIN.
    t.eq(load(&one.replace("-----BEGIN CERTIFICATE-----", "-----BEGIN CERTIFICATE----")), err(AnchorErrorKind::EndWithoutBegin, n), "short BEGIN dashes are text");
    t.eq(load(&one.replace("-----BEGIN CERTIFICATE-----", "-----BEGIN CERTIFICATE----- ")), err(AnchorErrorKind::EndWithoutBegin, n), "blank after BEGIN is text");
    t.eq(load(&one.replace("-----BEGIN CERTIFICATE-----", "-----BEGIN  CERTIFICATE-----")), err(AnchorErrorKind::EndWithoutBegin, n), "double blank label is text");
    t.eq(load(&one.replace("-----BEGIN CERTIFICATE-----", "-----BEGIN-----")), err(AnchorErrorKind::EndWithoutBegin, n), "empty label is text");
    // Inside a block the boundary rules stay strict.
    t.eq(load(&one.replace("-----END CERTIFICATE-----", "-----END CERTIFICATE----")), err(AnchorErrorKind::BadBoundary, n), "short END dashes inside a block");
    t.eq(load(&one.replace("-----END CERTIFICATE-----", "-----END CERTIFICATE----- ")), err(AnchorErrorKind::BadBoundary, n), "blank after END inside a block");
    let mut lines: Vec<&str> = one.lines().collect();
    lines.insert(2, "--------------------------------");
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBoundary, 3), "dashed separator inside a block");
    // Review of #123, finding 10: the comment styles of real bundles around the blocks.
    let inter_pem = pem("CERTIFICATE", &inter, "\n");
    let bundles = [
        alloc::format!("##\n## Bundle of CA Root Certificates\n##\n\nRoot A\n======\n{}\nIntermediate A\n==============\n{}", one, inter_pem),
        alloc::format!("-------------------------------------------------------------------\n# Root A\n{}-----------------\n{}--------\n", one, inter_pem),
        alloc::format!("Certificate:\n    Data:\n        Version: 3 (0x2)\n        Signature Algorithm: ecdsa-with-SHA256\n        Issuer: O=Slopinux test, CN=Root A\n        Subject: O=Slopinux test, CN=Root A\n---\n{}# Subject: CN=Intermediate A\n# Issuer: CN=Root A\n{}", one, inter_pem),
        alloc::format!("-----\n------\n-----BEGIN\n-----END\n{}{}", one, inter_pem),
    ];
    for (i, b) in bundles.iter().enumerate() {
        t.eq(load(b), ok(2), &alloc::format!("bundle comment style {}", i));
    }
    t.eq(load(&one.replace("-----BEGIN CERTIFICATE-----", " -----BEGIN CERTIFICATE-----")), err(AnchorErrorKind::EndWithoutBegin, n), "indented BEGIN is text, then END without BEGIN");
    t.eq(load(&alloc::format!("\u{feff}{}", one)), err(AnchorErrorKind::EndWithoutBegin, n), "byte order mark");
    let mut lines: Vec<&str> = one.lines().collect();
    let second = String::from(lines[2]);
    let with_space = alloc::format!("{} ", second);
    lines[2] = &with_space;
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBase64, 3), "blank at the end of a base64 line");
    let mut lines: Vec<&str> = one.lines().collect();
    lines.insert(2, "");
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBase64, 3), "empty line inside a block");
    let mut lines: Vec<&str> = one.lines().collect();
    lines.insert(1, "Proc-Type: 4,ENCRYPTED");
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBase64, 2), "header line");
    let mut lines: Vec<String> = one.lines().map(String::from).collect();
    lines[1].replace_range(0..1, "*");
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBase64, 2), "character outside base64");
    let mut lines: Vec<String> = one.lines().map(String::from).collect();
    lines[1].pop();
    t.eq(load(&(lines.join("\n") + "\n")), err(AnchorErrorKind::BadBase64, lines.len()), "one base64 character missing");
    // Valid base64, but not a certificate the parser accepts: the block is skipped and
    // reported with its BEGIN line (owners' answer to D-115 question A, 2026-12-07); a
    // file with nothing else is refused, never an empty trust set.
    let garbage = pem("CERTIFICATE", &[0x30, 0x03, 0x02, 0x01, 0x01], "\n");
    let unexpected = ErrorKind::Der(DerError::UnexpectedTag);
    t.eq(load(&garbage), err(AnchorErrorKind::NoUsableCertificate(unexpected), 1), "only a block that is not a certificate");
    t.check(!AnchorErrorKind::NoUsableCertificate(unexpected).message().is_empty(), "no usable certificate message");
    let mut extra = root.clone();
    extra.push(0);
    let block = pem("CERTIFICATE", &extra, "\n");
    t.eq(load(&block), err(AnchorErrorKind::NoUsableCertificate(ErrorKind::Der(DerError::TrailingData)), 1), "only a certificate with a trailing byte");
    let cut = &root[..root.len() - 1];
    let block = pem("CERTIFICATE", cut, "\n");
    t.eq(load(&block), err(AnchorErrorKind::NoUsableCertificate(ErrorKind::Der(DerError::Truncated)), 1), "only a truncated certificate");
    t.eq(load(&alloc::format!("{}{}", one, garbage)), ok_skipping(1, &[(n + 1, unexpected)]), "good then bad block");
    t.eq(load(&alloc::format!("{}{}", garbage, one)), ok_skipping(1, &[(1, unexpected)]), "bad then good block");
    t.eq(load(&alloc::format!("{}{}{}", garbage, garbage, one)), ok_skipping(1, &[(1, unexpected), (4, unexpected)]), "two bad blocks");
    t.eq(load(&alloc::format!("{}{}", garbage, garbage)), err(AnchorErrorKind::NoUsableCertificate(unexpected), 1), "two bad blocks only");
    // File-level errors still refuse the whole file, also after a good block and next to
    // skipped ones: bad base64, a private key (question H), another label.
    let mut bad64: Vec<String> = one.lines().map(String::from).collect();
    bad64[1].replace_range(0..1, "*");
    let bad64 = bad64.join("\n") + "\n";
    t.eq(load(&alloc::format!("{}{}", garbage, bad64)), err(AnchorErrorKind::BadBase64, 5), "bad base64 is not skipped");
    t.eq(load(&alloc::format!("{}{}{}", one, garbage, pem("PRIVATE KEY", &root, "\n"))), err(AnchorErrorKind::PrivateKey, n + 4), "private key after a skipped block");
    t.eq(load(&alloc::format!("{}{}", garbage, pem("X509 CRL", &root, "\n"))), err(AnchorErrorKind::UnexpectedLabel, 4), "other label after a skipped block");
    // A skipped certificate is never an anchor: a chain that needs it is refused.
    if let Ok(loaded) = TrustAnchors::from_pem(alloc::format!("{}{}", garbage, pem("CERTIFICATE", &inter, "\n")).as_bytes()) {
        let (anchors, skipped) = loaded.into_parts();
        t.eq(anchors.len(), 1, "one anchor kept");
        t.eq(skipped.len(), 1, "one block skipped");
        t.eq(anchors.get(0), Some(&inter[..]), "the kept anchor is the good one");
        t.check(skipped.iter().all(|s| !s.kind.message().is_empty()), "skipped blocks have a message");
    } else {
        t.check(false, "file with a skipped block loads");
    }

    // ---- D-115 question A, answered by the owners (2026-12-07): a bundle holding one
    // certificate sloptls cannot parse (serial number 0, as in six Mozilla roots) loads
    // the others and reports that one with its BEGIN line.
    let mut zero = Tbs::base();
    zero.serial = int(&[0]);
    let zero_pem = pem("CERTIFICATE", &zero.der(), "\n");
    let bundle = alloc::format!("# Root A\n{}# serial number 0\n{}{}", one, zero_pem, pem("CERTIFICATE", &inter, "\n"));
    let zero_begin = 1 + n + 1 + 1;
    t.eq(load(&bundle), ok_skipping(2, &[(zero_begin, ErrorKind::Malformed("serial number not positive"))]), "question A: the unparseable certificate is skipped with its line");

    // ---- limits: anchors, file size, block size
    let mut many = String::new();
    for _ in 0..MAX_ANCHORS {
        many.push_str(&one);
    }
    t.eq(load(&many), ok(MAX_ANCHORS), "anchors at the limit");
    many.push_str(&one);
    t.eq(load(&many).map_err(|e| e.kind), Err(AnchorErrorKind::TooManyCertificates), "anchors past the limit");
    // Skipped blocks count against the limit too, so the list of them is bounded.
    let mut many = String::from(&one);
    for _ in 1..MAX_ANCHORS {
        many.push_str(&garbage);
    }
    t.eq(load(&many).map(|(n, s)| (n, s.len())), Ok((1, MAX_ANCHORS - 1)), "skipped blocks up to the limit");
    many.push_str(&garbage);
    t.eq(load(&many).map_err(|e| e.kind), Err(AnchorErrorKind::TooManyCertificates), "skipped blocks past the limit");
    let mut big = one.clone();
    big.push_str(&"x".repeat(MAX_ANCHOR_FILE - big.len() - 1));
    big.push('\n');
    t.eq(big.len(), MAX_ANCHOR_FILE, "padded file size");
    t.eq(load(&big), ok(1), "file at the size limit");
    big.push('x');
    t.eq(load(&big), err(AnchorErrorKind::FileTooLarge, 0), "file past the size limit");
    let mut huge = String::from("-----BEGIN CERTIFICATE-----\n");
    for _ in 0..1400 {
        huge.push_str(&"A".repeat(64));
        huge.push('\n');
    }
    huge.push_str("-----END CERTIFICATE-----\n");
    let too_large = ErrorKind::TooLarge(Limit::CertificateSize);
    t.eq(load(&huge), err(AnchorErrorKind::NoUsableCertificate(too_large), 1), "only a block over the certificate size limit");
    t.eq(load(&alloc::format!("{}{}", huge, one)), ok_skipping(1, &[(1, too_large)]), "a block over the size limit is skipped");
    // The lines of a skipped oversized block are still checked as base64.
    let mut huge_bad = huge.clone();
    huge_bad.insert(huge_bad.len() - 30, '*');
    t.eq(load(&huge_bad).map_err(|e| e.kind), Err(AnchorErrorKind::BadBase64), "bad base64 in an oversized block");
    // Every base64 rule, not only the alphabet, holds for a block over the size limit
    // too (maintainer's review of PR #123, P3): bad padding or an incomplete final
    // quartet refuses the file at the END line, as in a block of ordinary size, also
    // next to a usable certificate and wherever in the block the fault is. 10 lines
    // stay under the size limit, 1,400 lines exceed it.
    type Mutation = fn(&mut Vec<String>);
    let mutations: [(&str, Mutation); 7] = [
        ("incomplete final quartet", |l| { let _ = l.last_mut().and_then(String::pop); }),
        ("three pad characters", |l| { if let Some(s) = l.last_mut() { s.replace_range(60..64, "A==="); } }),
        ("non-zero bits under one pad", |l| { if let Some(s) = l.last_mut() { s.replace_range(60..64, "AAB="); } }),
        ("non-zero bits under two pads", |l| { if let Some(s) = l.last_mut() { s.replace_range(60..64, "AB=="); } }),
        ("pad inside the final quartet", |l| { if let Some(s) = l.last_mut() { s.replace_range(60..64, "A=AA"); } }),
        ("data after a padded quartet", |l| { let k = l.len() - 2; l[k].replace_range(60..64, "AA=="); }),
        ("padded quartet in the first line", |l| { l[0].replace_range(0..4, "AA=="); }),
    ];
    for lines in [10usize, 1400] {
        let body: Vec<String> = (0..lines).map(|_| "A".repeat(64)).collect();
        let block = alloc::format!("-----BEGIN CERTIFICATE-----\n{}\n-----END CERTIFICATE-----\n", body.join("\n"));
        t.eq(load(&alloc::format!("{}{}", block, one)).map(|(n, s)| (n, s.len())), Ok((1, 1)), &alloc::format!("valid base64 block of {} lines is skipped", lines));
        for (name, mutate) in mutations {
            let mut bad = body.clone();
            mutate(&mut bad);
            let block = alloc::format!("-----BEGIN CERTIFICATE-----\n{}\n-----END CERTIFICATE-----\n", bad.join("\n"));
            let what = alloc::format!("{} in a block of {} lines", name, lines);
            t.eq(load(&alloc::format!("{}{}", block, one)), err(AnchorErrorKind::BadBase64, lines + 2), &alloc::format!("{}, before a usable certificate", what));
            t.eq(load(&alloc::format!("{}{}", one, block)), err(AnchorErrorKind::BadBase64, n + lines + 2), &alloc::format!("{}, after a usable certificate", what));
        }
    }

    // ---- from_der
    t.eq(TrustAnchors::from_der(&[&root, &inter]).map(|a| a.len()), Ok(2), "anchors from DER");
    t.eq(TrustAnchors::from_der(&[&root, &[0x30, 0x00]]).map(|a| a.len()), Err((1, ErrorKind::Der(DerError::Truncated))), "bad DER anchor");

    // ---- every error kind has a message
    for kind in [AnchorErrorKind::FileTooLarge, AnchorErrorKind::NoCertificates, AnchorErrorKind::TooManyCertificates,
                 AnchorErrorKind::PrivateKey, AnchorErrorKind::UnexpectedLabel, AnchorErrorKind::BadBoundary,
                 AnchorErrorKind::EndWithoutBegin, AnchorErrorKind::BeginInsideBlock, AnchorErrorKind::LabelMismatch,
                 AnchorErrorKind::Unterminated, AnchorErrorKind::BadBase64, AnchorErrorKind::NoUsableCertificate(ErrorKind::Expired)] {
        t.check(!kind.message().is_empty(), "anchor error message");
    }
}
