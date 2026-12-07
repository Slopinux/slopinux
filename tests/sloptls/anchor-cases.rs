//! The trust-anchor file parser (PEM, RFC 7468) and strict base64 (RFC 4648).

use alloc::string::String;
use alloc::vec::Vec;

use sloptls::anchors::base64_decode;
use sloptls::der::DerError;
use sloptls::error::{ErrorKind, Limit};
use sloptls::limits::{MAX_ANCHORS, MAX_ANCHOR_FILE};
use sloptls::{AnchorError, AnchorErrorKind, TrustAnchors};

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

fn load(text: &str) -> Result<usize, AnchorError> {
    TrustAnchors::from_pem(text.as_bytes()).map(|a| a.len())
}

fn err(kind: AnchorErrorKind, line: usize) -> Result<usize, AnchorError> {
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
    t.eq(load(&one), Ok(1), "one certificate");
    let two = alloc::format!("Root A\n{}\nexplanatory text\n\n{}trailing words", one, pem("CERTIFICATE", &inter, "\n"));
    t.eq(load(&two), Ok(2), "two certificates with text around them");
    t.eq(load(&pem("CERTIFICATE", &root, "\r\n")), Ok(1), "CRLF line endings");
    t.eq(load(one.trim_end()), Ok(1), "no final newline");
    match TrustAnchors::from_pem(two.as_bytes()) {
        Ok(a) => {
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
        t.eq(load(b), Ok(2), &alloc::format!("bundle comment style {}", i));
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
    // Valid base64, but not a certificate.
    let garbage = pem("CERTIFICATE", &[0x30, 0x03, 0x02, 0x01, 0x01], "\n");
    t.eq(load(&garbage), err(AnchorErrorKind::Certificate(ErrorKind::Der(DerError::UnexpectedTag)), 3), "block that is not a certificate");
    let mut extra = root.clone();
    extra.push(0);
    let block = pem("CERTIFICATE", &extra, "\n");
    t.eq(load(&block), err(AnchorErrorKind::Certificate(ErrorKind::Der(DerError::TrailingData)), block.lines().count()), "certificate with a trailing byte");
    let cut = &root[..root.len() - 1];
    let block = pem("CERTIFICATE", cut, "\n");
    t.eq(load(&block), err(AnchorErrorKind::Certificate(ErrorKind::Der(DerError::Truncated)), block.lines().count()), "truncated certificate");
    // One bad block refuses the whole file.
    t.eq(load(&alloc::format!("{}{}", one, garbage)).map(|_| ()), Err(AnchorError { kind: AnchorErrorKind::Certificate(ErrorKind::Der(DerError::UnexpectedTag)), line: n + 3 }), "good then bad block");

    // ---- D-115 open question A (awaiting the owners' answer): a file holding one
    // certificate sloptls cannot parse is refused as a whole. This pins today's
    // behaviour on a synthetic bundle (serial number 0, as in six Mozilla roots).
    let mut zero = Tbs::base();
    zero.serial = int(&[0]);
    let zero_pem = pem("CERTIFICATE", &zero.der(), "\n");
    let bundle = alloc::format!("# Root A\n{}# serial number 0\n{}{}", one, zero_pem, pem("CERTIFICATE", &inter, "\n"));
    let zero_end = 1 + n + 1 + zero_pem.lines().count();
    t.eq(load(&bundle), err(AnchorErrorKind::Certificate(ErrorKind::Malformed("serial number not positive")), zero_end), "question A: one unparseable certificate refuses the whole file");

    // ---- limits: anchors, file size, block size
    let mut many = String::new();
    for _ in 0..MAX_ANCHORS {
        many.push_str(&one);
    }
    t.eq(load(&many), Ok(MAX_ANCHORS), "anchors at the limit");
    many.push_str(&one);
    t.eq(load(&many).map_err(|e| e.kind), Err(AnchorErrorKind::TooManyCertificates), "anchors past the limit");
    let mut big = one.clone();
    big.push_str(&"x".repeat(MAX_ANCHOR_FILE - big.len() - 1));
    big.push('\n');
    t.eq(big.len(), MAX_ANCHOR_FILE, "padded file size");
    t.eq(load(&big), Ok(1), "file at the size limit");
    big.push('x');
    t.eq(load(&big), err(AnchorErrorKind::FileTooLarge, 0), "file past the size limit");
    let mut huge = String::from("-----BEGIN CERTIFICATE-----\n");
    for _ in 0..1400 {
        huge.push_str(&"A".repeat(64));
        huge.push('\n');
    }
    huge.push_str("-----END CERTIFICATE-----\n");
    t.eq(load(&huge).map_err(|e| e.kind), Err(AnchorErrorKind::Certificate(ErrorKind::TooLarge(Limit::CertificateSize))), "block over the certificate size limit");

    // ---- from_der
    t.eq(TrustAnchors::from_der(&[&root, &inter]).map(|a| a.len()), Ok(2), "anchors from DER");
    t.eq(TrustAnchors::from_der(&[&root, &[0x30, 0x00]]).map(|a| a.len()), Err((1, ErrorKind::Der(DerError::Truncated))), "bad DER anchor");

    // ---- every error kind has a message
    for kind in [AnchorErrorKind::FileTooLarge, AnchorErrorKind::NoCertificates, AnchorErrorKind::TooManyCertificates,
                 AnchorErrorKind::PrivateKey, AnchorErrorKind::UnexpectedLabel, AnchorErrorKind::BadBoundary,
                 AnchorErrorKind::EndWithoutBegin, AnchorErrorKind::BeginInsideBlock, AnchorErrorKind::LabelMismatch,
                 AnchorErrorKind::Unterminated, AnchorErrorKind::BadBase64, AnchorErrorKind::Certificate(ErrorKind::Expired)] {
        t.check(!kind.message().is_empty(), "anchor error message");
    }
}
