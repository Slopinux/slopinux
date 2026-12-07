//! Shared helpers of the sloptls test programs: hex, a small DER writer, the generated
//! certificates by name, and a check counter. Each test program uses part of it.

#![allow(dead_code)]

use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::errln;

#[path = "x509-cases.rs"]
pub mod cases;

pub fn unhex(text: &str) -> Vec<u8> {
    let digit = |c: u8| match c {
        b'0'..=b'9' => c - b'0',
        b'a'..=b'f' => c - b'a' + 10,
        b'A'..=b'F' => c - b'A' + 10,
        _ => 0xff,
    };
    let bytes = text.as_bytes();
    let mut out = Vec::with_capacity(bytes.len() / 2);
    let mut i = 0;
    while i + 1 < bytes.len() {
        if bytes[i] == b' ' || bytes[i] == b'\n' {
            i += 1;
            continue;
        }
        out.push(digit(bytes[i]) << 4 | digit(bytes[i + 1]));
        i += 2;
    }
    out
}

pub fn hex(bytes: &[u8]) -> String {
    let mut s = String::new();
    for b in bytes {
        let d = b"0123456789abcdef";
        s.push(d[usize::from(b >> 4)] as char);
        s.push(d[usize::from(b & 15)] as char);
    }
    s
}

/// The DER of a generated certificate.
pub fn cert(name: &str) -> Vec<u8> {
    for c in cases::CERTIFICATES {
        if c.name == name {
            return unhex(c.der);
        }
    }
    errln!("sloptls test: no generated certificate {}", name).ok();
    Vec::new()
}

/// The issuer's name of a generated certificate.
pub fn issuer_of(name: &str) -> &'static str {
    for c in cases::CERTIFICATES {
        if c.name == name {
            return c.issuer;
        }
    }
    ""
}

// ---- DER writer (X.690 definite lengths, shortest form)

pub fn tlv(tag: u8, content: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(content.len() + 6);
    out.push(tag);
    let n = content.len();
    if n < 0x80 {
        out.push(n as u8);
    } else {
        let bytes = (n as u32).to_be_bytes();
        let skip = bytes.iter().take_while(|&&b| b == 0).count();
        out.push(0x80 | (4 - skip) as u8);
        out.extend_from_slice(&bytes[skip..]);
    }
    out.extend_from_slice(content);
    out
}

pub fn cat(parts: &[&[u8]]) -> Vec<u8> {
    let mut out = Vec::new();
    for p in parts {
        out.extend_from_slice(p);
    }
    out
}

pub fn seq(parts: &[&[u8]]) -> Vec<u8> {
    tlv(0x30, &cat(parts))
}

pub fn set(parts: &[&[u8]]) -> Vec<u8> {
    tlv(0x31, &cat(parts))
}

pub fn oid(content: &[u8]) -> Vec<u8> {
    tlv(0x06, content)
}

pub fn int(content: &[u8]) -> Vec<u8> {
    tlv(0x02, content)
}

pub fn utf8(text: &str) -> Vec<u8> {
    tlv(0x0c, text.as_bytes())
}

/// A Name with one attribute per RDN: commonName = each text.
pub fn name(cns: &[&str]) -> Vec<u8> {
    let mut rdns = Vec::new();
    for cn in cns {
        rdns.extend_from_slice(&set(&[&seq(&[&oid(&[0x55, 0x04, 0x03]), &utf8(cn)])]));
    }
    tlv(0x30, &rdns)
}

pub fn ext(oid_content: &[u8], critical: bool, value: &[u8]) -> Vec<u8> {
    if critical {
        seq(&[&oid(oid_content), &[0x01, 0x01, 0xff], &tlv(0x04, value)])
    } else {
        seq(&[&oid(oid_content), &tlv(0x04, value)])
    }
}

/// Fields of a certificate to build for parser tests (the signature is not valid).
pub struct Tbs {
    pub version: Vec<u8>,
    pub serial: Vec<u8>,
    pub algorithm: Vec<u8>,
    pub issuer: Vec<u8>,
    pub validity: Vec<u8>,
    pub subject: Vec<u8>,
    pub spki: Vec<u8>,
    pub unique_ids: Vec<u8>,
    pub extensions: Option<Vec<Vec<u8>>>,
    pub outer_algorithm: Option<Vec<u8>>,
    pub signature: Vec<u8>,
}

pub const ECDSA_SHA256: &[u8] = &[0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02];

pub fn p256_spki() -> Vec<u8> {
    let mut point = Vec::from([0x04u8; 1]);
    point.extend_from_slice(&[0x11; 64]);
    seq(&[
        &seq(&[&oid(&[0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01]), &oid(&[0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07])]),
        &tlv(0x03, &cat(&[&[0], &point])),
    ])
}

impl Tbs {
    pub fn base() -> Tbs {
        Tbs {
            version: tlv(0xa0, &int(&[2])),
            serial: int(&[0x01]),
            algorithm: Vec::from(ECDSA_SHA256),
            issuer: name(&["Issuer"]),
            validity: seq(&[&tlv(0x17, b"260101000000Z"), &tlv(0x17, b"300101000000Z")]),
            subject: name(&["Subject"]),
            spki: p256_spki(),
            unique_ids: Vec::new(),
            extensions: None,
            outer_algorithm: None,
            signature: Vec::from(&[0x30, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01][..]),
        }
    }

    pub fn tbs(&self) -> Vec<u8> {
        let mut parts: Vec<&[u8]> = alloc::vec![&self.version, &self.serial, &self.algorithm, &self.issuer, &self.validity, &self.subject, &self.spki, &self.unique_ids];
        let exts;
        if let Some(list) = &self.extensions {
            let refs: Vec<&[u8]> = list.iter().map(|e| e.as_slice()).collect();
            exts = tlv(0xa3, &seq(&refs));
            parts.push(&exts);
        }
        seq(&parts)
    }

    pub fn der(&self) -> Vec<u8> {
        let outer = self.outer_algorithm.clone().unwrap_or_else(|| self.algorithm.clone());
        seq(&[&self.tbs(), &outer, &tlv(0x03, &cat(&[&[0], &self.signature]))])
    }
}

/// Counts checks and prints the failed ones.
pub struct Tally {
    pub checks: usize,
    pub failures: usize,
}

impl Tally {
    pub fn new() -> Tally {
        Tally { checks: 0, failures: 0 }
    }

    pub fn check(&mut self, ok: bool, what: &str) {
        self.checks += 1;
        if !ok {
            self.failures += 1;
            errln!("FAIL: {}", what).ok();
        }
    }

    /// Checks that `got` equals `want` and prints both if not.
    pub fn eq<T: PartialEq + core::fmt::Debug>(&mut self, got: T, want: T, what: &str) {
        let ok = got == want;
        self.checks += 1;
        if !ok {
            self.failures += 1;
            errln!("FAIL: {}: got {:?}, want {:?}", what, got, want).ok();
        }
    }
}
