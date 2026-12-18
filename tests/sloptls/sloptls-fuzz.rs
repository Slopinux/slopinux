//! Stage 8 #13 part 3 (D-115, Stage 8 criterion 3): generated-input test of sloptls.
//!
//! Usage: sloptls-fuzz SEED COUNT [tls] ("tls": only the TLS families). Four families of COUNT inputs each, from a
//! deterministic generator seeded with SEED; a panic aborts (SIGABRT), which the runner
//! reports. Besides "no panic" each family checks properties:
//!
//! - x509: the generated certificates mutated bit by bit, byte by byte and field by
//!   field (a TLV's tag, length or contents), truncated, extended, spliced or replaced.
//!   Parsing is deterministic; a parsed tbsCertificate lies inside the input; and the
//!   oracle: a certificate whose signature verifies under a generated key has a
//!   tbsCertificate the holder of that key signed (so the signature covers every byte
//!   of it). Every mutant is also run through chain validation.
//! - chains: the generated chain cases with certificates dropped, repeated, reordered,
//!   mutated, replaced by a sibling signed by the same issuer (near-valid variants), or
//!   added (also as changed bytes), with alternative anchors (pinned certificates,
//!   anchors refused for their own signature, twins that fail their own checks put
//!   first), hosts and times; validation must not panic, must be deterministic, an
//!   unchanged case keeps its expected verdict, and every accepted mutated chain must
//!   be explained by the generator's metadata and the rules (see `explained`): the
//!   anchor point, real signers and no changed bytes up to it, validity, names, no
//!   certificate a case refuses for what it is, anything after it ignored.
//! - anchors: PEM files built from the generated certificates (some of which the
//!   parser refuses) and mutated as text (characters, line endings, labels, lines
//!   dropped or doubled, truncation); a file that loads holds only certificates that
//!   parse, at most the limit, and every CERTIFICATE block is an anchor or a skipped
//!   block reported at its BEGIN line.
//! - hosts: random host strings over the characters that matter (letters, digits, dot,
//!   hyphen, colon, brackets, '*', '%', '_', NUL, bytes over 127) and random presented
//!   names; a DNS name that parses is lower case and matches itself as a presented
//!   name; random IPv4/IPv6 addresses written in every text form parse back to the
//!   same bytes.
//!
//! - tls (part 4, D-117): the TLS 1.3 client on mutated, re-framed and re-fragmented
//!   server flights from a recorded valid handshake, and on mutated post-handshake
//!   messages (`tls-fuzz.rs` has the oracles); count / 4 and count / 16 inputs.
//!
//! Prints `sloptls-fuzz: PASS (...)` or the first failing input in hex; exit 0 or 1.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use sloplibc::{errln, outln};
use sloptls::host::{dns_matches, matches, ServerName};
use sloptls::{verify_server, Certificate, TrustAnchors, UnixTime};

sloplibc::entry!(sloptls_fuzz);

#[path = "support.rs"]
mod support;
#[path = "anchor-cases.rs"]
#[allow(dead_code)]
mod anchor_cases;
#[path = "chain-cases.rs"]
#[allow(dead_code)]
mod chain_cases;
#[path = "tls-server.rs"]
mod tls_server;
#[path = "tls-fuzz.rs"]
mod tls_fuzz;

use support::{cases, cert, hex, issuer_of, tlv};

/// xorshift64*: fast and deterministic.
pub struct Rng(u64);

impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 >> 12;
        self.0 ^= self.0 << 25;
        self.0 ^= self.0 >> 27;
        self.0.wrapping_mul(0x2545_f491_4f6c_dd1d)
    }
    pub fn below(&mut self, n: usize) -> usize {
        if n == 0 {
            0
        } else {
            (self.next() % n as u64) as usize
        }
    }
    pub fn byte(&mut self) -> u8 {
        self.next() as u8
    }
}

fn parse_number(arg: &[u8]) -> Option<u64> {
    let text = core::str::from_utf8(arg).ok()?;
    match text.strip_prefix("0x") {
        Some(h) => u64::from_str_radix(h, 16).ok(),
        None => text.parse().ok(),
    }
}

pub struct Failure(String);

pub fn fail(what: &str, input: &[u8]) -> Failure {
    Failure(format!("{}: input {}", what, hex(input)))
}

/// Offsets of every TLV header in a DER value (walking constructed values), bounded.
fn tlv_offsets(der: &[u8]) -> Vec<(usize, usize)> {
    // (offset of the identifier, offset of the contents)
    let mut out = Vec::new();
    let mut stack = alloc::vec![(0usize, der.len())];
    while let Some((start, end)) = stack.pop() {
        let mut pos = start;
        while pos + 2 <= end && out.len() < 4096 {
            let tag = der[pos];
            let first = der[pos + 1];
            let (len, hdr) = if first < 0x80 {
                (usize::from(first), 2)
            } else {
                let n = usize::from(first & 0x7f);
                if n == 0 || n > 3 || pos + 2 + n > end {
                    break;
                }
                (der[pos + 2..pos + 2 + n].iter().fold(0usize, |v, b| v << 8 | usize::from(*b)), 2 + n)
            };
            let content = pos + hdr;
            if content + len > end {
                break;
            }
            out.push((pos, content));
            if tag & 0x20 != 0 {
                stack.push((content, content + len));
            } else if tag == 0x04 || tag == 0x03 {
                // Encapsulated structures (extension values, keys).
                let skip = usize::from(tag == 0x03);
                if len > skip {
                    stack.push((content + skip, content + len));
                }
            }
            pos = content + len;
        }
    }
    out
}

/// One mutation of `original`; returns the result and what was done (for failure
/// dumps). Kinds 10 and 11 are near-valid on purpose: the certificate unchanged, or
/// replaced by another generated certificate, so the signature oracle sees valid
/// signatures over other tbsCertificates often (review of PR #123, round 2).
fn mutate(rng: &mut Rng, original: &[u8], all: &[Vec<u8>]) -> (Vec<u8>, String) {
    let mut m = Vec::from(original);
    let n = m.len().max(1);
    let what = match rng.below(12) {
        0 | 1 => {
            let i = rng.below(n * 8);
            if let Some(b) = m.get_mut(i / 8) {
                *b ^= 1 << (i % 8);
            }
            format!("bit {} flipped", i)
        }
        2 => {
            let i = rng.below(n);
            let v = rng.byte();
            if let Some(b) = m.get_mut(i) {
                *b = v;
            }
            format!("byte {} set to {:#04x}", i, v)
        }
        3 => {
            let k = rng.below(n);
            m.truncate(k);
            format!("truncated to {} bytes", k)
        }
        4 => {
            let i = rng.below(n).min(m.len());
            let v = rng.byte();
            m.insert(i, v);
            format!("byte {:#04x} inserted at {}", v, i)
        }
        5 => {
            if m.is_empty() {
                String::from("nothing to remove")
            } else {
                let i = rng.below(m.len());
                m.remove(i);
                format!("byte {} removed", i)
            }
        }
        6 | 7 => {
            // Field level: change a TLV's identifier, length or contents.
            let offsets = tlv_offsets(&m);
            if offsets.is_empty() {
                String::from("no TLV to change")
            } else {
                let (at, content) = offsets[rng.below(offsets.len())];
                match rng.below(5) {
                    0 => {
                        m[at] = rng.byte();
                        format!("identifier at {} set to {:#04x}", at, m[at])
                    }
                    1 => {
                        m[at + 1] = m[at + 1].wrapping_add(1);
                        format!("length byte at {} incremented", at + 1)
                    }
                    2 => {
                        m[at + 1] = m[at + 1].wrapping_sub(1);
                        format!("length byte at {} decremented", at + 1)
                    }
                    3 => {
                        m[at + 1] = 0x80 | (rng.byte() & 0x07);
                        format!("length byte at {} set to {:#04x}", at + 1, m[at + 1])
                    }
                    _ => {
                        if content < m.len() {
                            let i = content + rng.below(m.len() - content);
                            m[i] = rng.byte();
                            format!("content byte {} of the TLV at {} set to {:#04x}", i, at, m[i])
                        } else {
                            String::from("empty TLV contents")
                        }
                    }
                }
            }
        }
        8 => {
            // Splice: the head of this certificate and the tail of another.
            let oi = rng.below(all.len());
            let other = &all[oi];
            let cut = rng.below(n).min(m.len());
            let from = rng.below(other.len().max(1)).min(other.len());
            m.truncate(cut);
            m.extend_from_slice(&other[from..]);
            format!("spliced: {} bytes, then {} from offset {}", cut, cases::CERTIFICATES[oi].name, from)
        }
        9 => {
            let k = 1 + rng.below(8);
            for _ in 0..k {
                let i = rng.below(n * 8);
                if let Some(b) = m.get_mut(i / 8) {
                    *b ^= 1 << (i % 8);
                }
            }
            format!("{} random bits flipped", k)
        }
        10 => String::from("unchanged"),
        _ => {
            let oi = rng.below(all.len());
            m = all[oi].clone();
            format!("replaced by {}", cases::CERTIFICATES[oi].name)
        }
    };
    (m, what)
}

/// The tbsCertificate of a DER certificate, found by walking the encoding (not with
/// sloptls's parser, so damaged generated certificates count too): the first value
/// inside the outer SEQUENCE.
fn raw_tbs(der: &[u8]) -> Option<&[u8]> {
    let header = |d: &[u8], at: usize| -> Option<(usize, usize)> {
        let first = *d.get(at + 1)?;
        if first < 0x80 {
            return Some((2, usize::from(first)));
        }
        let k = usize::from(first & 0x7f);
        let len = d.get(at + 2..at + 2 + k)?.iter().fold(0usize, |v, b| v << 8 | usize::from(*b));
        Some((2 + k, len))
    };
    let (outer, _) = header(der, 0)?;
    let (h, len) = header(der, outer)?;
    der.get(outer..outer + h + len)
}

/// For each generated certificate: the label of the key that signed it and its
/// tbsCertificate.
fn signed_tbs(ders: &[Vec<u8>]) -> Vec<(&'static str, Vec<u8>)> {
    cases::CERTIFICATES.iter().zip(ders).filter_map(|(c, d)| raw_tbs(d).map(|t| (c.signer, Vec::from(t)))).collect()
}

/// The key label of a generated certificate (its `subject_id` ends in "|label").
fn key_label(c: &cases::Cert) -> &'static str {
    c.subject_id.rsplit('|').next().unwrap_or("")
}

fn dump_certificate(ders: &[Vec<u8>], der: &[u8]) -> String {
    match generated(ders, der) {
        Some(c) => String::from(c.name),
        None => format!("(changed) {}", hex(der)),
    }
}

/// Minimum number of times each oracle must be exercised per run, as a fraction of the
/// inputs per family: a drop in coverage fails the run instead of passing silently.
fn minimum(count: usize, per: usize) -> usize {
    count / per
}

/// The x509 family; returns (parsed, signature oracle exercised, of which over another
/// generated certificate's tbsCertificate).
fn x509_family(rng: &mut Rng, count: usize, names: &[&str], ders: &[Vec<u8>], anchors: &TrustAnchors) -> Result<(usize, usize, usize), Failure> {
    let host = ServerName::parse(b"www.example.test").map_err(|_| Failure(String::from("host")))?;
    let signed = signed_tbs(ders);
    let mut parsed_ok = 0usize;
    let mut verified = 0usize;
    let mut verified_other = 0usize;
    for _ in 0..count {
        let which = rng.below(names.len());
        let original = &ders[which];
        let (m, what) = mutate(rng, original, ders);
        let dump = |problem: &str| Failure(format!("{}: original {}, mutation {}, input {}", problem, names[which], what, hex(&m)));
        let first = Certificate::parse(&m);
        let again = Certificate::parse(&m);
        if first.is_ok() != again.is_ok() || first.as_ref().err() != again.as_ref().err() {
            return Err(dump("parse not deterministic"));
        }
        let Ok(c) = first else { continue };
        parsed_ok += 1;
        let base = m.as_ptr() as usize;
        let tbs = c.tbs().as_ptr() as usize;
        if tbs < base || tbs + c.tbs().len() > base + m.len() {
            return Err(dump("tbs outside the input"));
        }
        // The signature oracle: whatever the mutation did, a signature that verifies
        // under a key covers a tbsCertificate the holder of that key signed. Compared
        // with every tbsCertificate the generator had that key sign, not only the
        // original's (a mutation can turn one certificate into another real one).
        let issuer_name = issuer_of(names[which]);
        let issuer_der = cert(issuer_name);
        let key = cases::CERTIFICATES.iter().find(|x| x.name == issuer_name).map(key_label).unwrap_or("");
        if let Ok(issuer) = Certificate::parse(&issuer_der) {
            if c.verify_signature_by(&issuer).is_ok() {
                verified += 1;
                if !signed.iter().any(|(signer, t)| *signer == key && t.as_slice() == c.tbs()) {
                    return Err(dump(&format!("signature verifies under key {} over a tbsCertificate that key never signed", key)));
                }
                if raw_tbs(original) != Some(c.tbs()) {
                    verified_other += 1;
                }
            }
        }
        let _ = verify_server(&[&m, &issuer_der], anchors, &host, UnixTime(cases::CASES[0].time));
    }
    if count >= 1000 && (verified < minimum(count, 30) || verified_other < minimum(count, 200)) {
        return Err(Failure(format!("x509 signature oracle exercised only {} times ({} over another generated certificate)", verified, verified_other)));
    }
    Ok((parsed_ok, verified, verified_other))
}

/// The generated certificate with exactly these bytes, if any (`ders` is the decoded
/// list, in the order of `cases::CERTIFICATES`).
fn generated(ders: &[Vec<u8>], der: &[u8]) -> Option<&'static cases::Cert> {
    ders.iter().position(|d| d.as_slice() == der).map(|i| &cases::CERTIFICATES[i])
}

/// Error kinds that depend on where a certificate is used (time, host, position, path
/// shape), not on the certificate itself: a certificate expected to fail with one of
/// them in some case may still be valid elsewhere.
const POSITIONAL: &[&str] = &["Expired", "NotYetValid", "HostNameMismatch", "UnknownIssuer", "ChainTooLong", "PathLengthExceeded", "IssuerMismatch", "LeafIsCa"];

/// Error kinds about a certificate's own signature, value or algorithm, which is never
/// judged when the certificate is a trust anchor (an anchor is trusted by being in the
/// file, RFC 5280 6.1.1 (d); owners' answers to O-16 and G, 2026-12-07): a certificate
/// refused only for one of these may still end a path as an anchor.
const OWN_SIGNATURE: &[&str] = &["BadSignature", "AlgorithmKeyMismatch", "Sha1Signature", "UnsupportedSignatureAlgorithm", "PssParameters"];

/// Error kinds about a certificate's key: an anchor refused for one of these is passed
/// over when path building looks for the issuer, like one whose key does not verify.
const KEY_REFUSED: &[&str] = &["RsaKeyTooSmall", "RsaKeyTooLarge", "RsaExponent", "InvalidPublicKey", "UnsupportedCurve", "UnsupportedKeyAlgorithm", "CompressedPoint"];

/// Certificates some generated case expects to be refused for what they are (their
/// error is not positional), as (label, kind).
fn refused_certificates() -> Vec<(&'static str, &'static str)> {
    let mut bad = Vec::new();
    for c in cases::CASES {
        let Some((kind, at)) = c.expect.split_once('@') else { continue };
        let kind = kind.split('(').next().unwrap_or(kind);
        if POSITIONAL.contains(&kind) {
            continue;
        }
        let label = match at {
            "A" if c.anchors.len() == 1 => c.anchors[0],
            r if r.starts_with('R') => match r[1..].parse::<usize>().ok().and_then(|i| c.chain.get(i)) {
                Some(l) => l,
                None => continue,
            },
            _ => continue,
        };
        bad.push((label, kind));
    }
    bad
}

/// The host matches one of the generator's subjectAltName texts, ASCII case-insensitively
/// (RFC 9525 6.3): literally, or under a
/// wildcard that is the whole leftmost label with at least two labels after it.
fn names_match(names: &str, host: &[u8]) -> bool {
    let host = core::str::from_utf8(host).unwrap_or("");
    let ip = |t: &str| t.trim_start_matches('[').trim_end_matches(']').parse::<core::net::IpAddr>().ok();
    if let Some(address) = ip(host) {
        // IP hosts: the same address (core::net's parser, not sloptls's).
        return names.split(',').any(|n| ip(n) == Some(address));
    }
    names.split(',').any(|n| {
        n.eq_ignore_ascii_case(host)
            || n.strip_prefix("*.").is_some_and(|rest| rest.contains('.') && host.split_once('.').is_some_and(|(first, tail)| !first.is_empty() && tail.eq_ignore_ascii_case(rest)))
    })
}

/// Why an accepted chain is explained: the anchor, how many received certificates after
/// the anchor point were ignored (and how many of those were changed bytes), and
/// whether an earlier matching anchor failed its own checks.
struct Explanation {
    anchor: &'static str,
    ignored: usize,
    ignored_changed: usize,
    later_anchor: bool,
}

/// The oracle for an accepted mutated chain (review of #123, finding 12; anchors
/// corrected in round 2; the owners' answers of 2026-12-07 in fix round 2), from the
/// generator's metadata only, not from sloptls. `list` holds each received
/// certificate's generated original, or `None` for changed bytes. It walks the list as
/// the rules say, independently of sloptls's code:
/// - the server's list has at most 8 entries;
/// - at position i the certificate must be a generated one, unchanged;
/// - if it is byte for byte one of the anchors, that is the anchor point; the anchor
///   must pass the anchor rules (validity; no refusal some case has for what it is,
///   except refusals of its own signature: `OWN_SIGNATURE`);
/// - else it must pass the path rules (validity; no refusal of any kind);
/// - if anchors carry its real issuer's name and key (`subject_id` = its `issuer_id`)
///   and a key the policy accepts (`KEY_REFUSED`), that is the anchor point: one of
///   them must pass the anchor rules (any of them, in file order: owners' answer to D),
///   else the chain must not be accepted;
/// - else the next certificate must be its real issuer (`subject_id` = `issuer_id`);
/// - the path counts at most 8 certificates with its anchor, and the host is among the
///   server certificate's names.
///
/// Certificates after the anchor point are not looked at (owners' answer to O-6): they
/// may be anything, changed bytes included. Certificates before it may not.
fn explained(list: &[Option<&'static cases::Cert>], anchors: &[&'static cases::Cert], host: &[u8], time: i64, bad: &[(&str, &str)]) -> Option<Explanation> {
    let valid_at = |c: &cases::Cert| c.not_before <= time && time <= c.not_after;
    let refused = |c: &cases::Cert, except: &[&str]| bad.iter().any(|(l, k)| *l == c.name && !except.contains(k));
    let path_ok = |c: &cases::Cert| valid_at(c) && !refused(c, &[]);
    let anchor_ok = |c: &cases::Cert| valid_at(c) && !refused(c, OWN_SIGNATURE);
    let key_refused = |c: &cases::Cert| bad.iter().any(|(l, k)| *l == c.name && KEY_REFUSED.contains(k));
    if list.len() > 8 {
        return None;
    }
    let server = list.first().copied().flatten()?;
    let rest = |point: usize| {
        let after = &list[point + 1..];
        (after.len(), after.iter().filter(|c| c.is_none()).count())
    };
    for i in 0..list.len() {
        let c = list[i]?;
        if anchors.iter().any(|a| a.der == c.der) {
            if !anchor_ok(c) || i + 1 > 8 || !names_match(server.names, host) {
                return None;
            }
            let (ignored, ignored_changed) = rest(i);
            return Some(Explanation { anchor: c.name, ignored, ignored_changed, later_anchor: false });
        }
        if !path_ok(c) {
            return None;
        }
        let candidates: Vec<&&cases::Cert> = anchors.iter().filter(|a| a.subject_id == c.issuer_id && !key_refused(a)).collect();
        if !candidates.is_empty() {
            let pass = candidates.iter().position(|a| anchor_ok(a))?;
            if i + 2 > 8 || !names_match(server.names, host) {
                return None;
            }
            let (ignored, ignored_changed) = rest(i);
            return Some(Explanation { anchor: candidates[pass].name, ignored, ignored_changed, later_anchor: pass > 0 });
        }
        match list.get(i + 1) {
            Some(Some(next)) if next.subject_id == c.issuer_id => {}
            _ => return None,
        }
    }
    None
}

/// How often the chain oracles ran (the PASS line and the minimums).
#[derive(Default)]
struct ChainCounts {
    /// Unchanged cases accepted.
    unchanged: usize,
    /// Mutated chains accepted and explained.
    mutated: usize,
    /// ... ending at an anchor the case did not list.
    other_anchor: usize,
    /// ... ending at an anchor some case refuses for its own signature.
    own_signature: usize,
    /// ... with received certificates ignored after the anchor point.
    ignored: usize,
    /// ... of which some were changed bytes.
    ignored_changed: usize,
    /// ... ending at a matching anchor after one that failed its own checks.
    later_anchor: usize,
}

fn chain_family(rng: &mut Rng, count: usize, ders: &[Vec<u8>]) -> Result<ChainCounts, Failure> {
    let hosts: &[&[u8]] = &[b"www.example.test", b"example.test", b"a.wild.example.test", b"192.0.2.1", b"2001:db8::1", b"other.example.test"];
    let bad = refused_certificates();
    let mut n = ChainCounts::default();
    // Half the inputs start from a case that is accepted, so that near-valid mutations
    // (one step, the case's host and time) reach the accepted-chain oracle often.
    let accepted_cases: Vec<&cases::Case> = cases::CASES.iter().filter(|c| c.expect.starts_with("ok")).collect();
    for _ in 0..count {
        let case = if rng.below(2) == 0 { accepted_cases[rng.below(accepted_cases.len())] } else { &cases::CASES[rng.below(cases::CASES.len())] };
        if rng.below(8) == 0 {
            // Unchanged: the verdict is the generated one.
            let r = chain_cases::run_case(case);
            if r.is_ok() != case.expect.starts_with("ok") {
                return Err(Failure(format!("unchanged case {} changed verdict", case.name)));
            }
            n.unchanged += usize::from(r.is_ok());
            continue;
        }
        let mut log: Vec<String> = Vec::new();
        let mut chain: Vec<Vec<u8>> = case.chain.iter().map(|n| cert(n)).collect();
        let steps = if rng.below(2) == 0 { 1 } else { 1 + rng.below(3) };
        for _ in 0..steps {
            match rng.below(8) {
                0 if !chain.is_empty() => {
                    let i = rng.below(chain.len());
                    chain.remove(i);
                    log.push(format!("removed {}", i));
                }
                1 if !chain.is_empty() => {
                    let i = rng.below(chain.len());
                    let c = chain[i].clone();
                    let j = rng.below(chain.len() + 1);
                    chain.insert(j, c);
                    log.push(format!("copied {} to {}", i, j));
                }
                2 if chain.len() > 1 => {
                    let (i, j) = (rng.below(chain.len()), rng.below(chain.len()));
                    chain.swap(i, j);
                    log.push(format!("swapped {} and {}", i, j));
                }
                3 if !chain.is_empty() => {
                    let i = rng.below(chain.len());
                    let (m, what) = mutate(rng, &chain[i].clone(), ders);
                    chain[i] = m;
                    log.push(format!("certificate {}: {}", i, what));
                }
                4 | 5 if !chain.is_empty() => {
                    // Near-valid: a sibling the same issuer signed with other fields
                    // (the generated variants: expired, other key usage, names, ...).
                    let i = rng.below(chain.len());
                    if let Some(me) = generated(ders, &chain[i]) {
                        let siblings: Vec<&cases::Cert> = cases::CERTIFICATES.iter().filter(|c| c.issuer == me.issuer && c.name != me.name).collect();
                        if !siblings.is_empty() {
                            let pick = siblings[rng.below(siblings.len())].name;
                            chain[i] = ders[cases::CERTIFICATES.iter().position(|c| c.name == pick).unwrap_or(0)].clone();
                            log.push(format!("certificate {} replaced by sibling {}", i, pick));
                        }
                    }
                }
                6 => {
                    // Changed bytes at the end, where the anchor point usually is
                    // before them (owners' answer to O-6: ignored there, refused
                    // before it).
                    let k = rng.below(ders.len());
                    let (m, what) = mutate(rng, &ders[k], ders);
                    chain.push(m);
                    log.push(format!("appended {} changed: {}", cases::CERTIFICATES[k].name, what));
                }
                _ => {
                    let k = rng.below(ders.len());
                    chain.push(ders[k].clone());
                    log.push(format!("appended {}", cases::CERTIFICATES[k].name));
                }
            }
        }
        let mut anchor_ders: Vec<Vec<u8>> = case.anchors.iter().map(|n| cert(n)).collect();
        match rng.below(6) {
            4 => {
                // Owners' answer to D: an anchor with the name and key of a received
                // certificate's real issuer that fails its own checks (expired, not a
                // CA, ...), put before the case's anchors.
                if let Some(me) = chain.get(rng.below(chain.len().max(1))).and_then(|d| generated(ders, d)) {
                    let twins: Vec<usize> = (0..ders.len()).filter(|&i| {
                        let c = &cases::CERTIFICATES[i];
                        c.subject_id == me.issuer_id && (c.not_after < case.time || c.not_before > case.time || bad.iter().any(|(l, k)| *l == c.name && !OWN_SIGNATURE.contains(k)))
                    }).collect();
                    if !twins.is_empty() {
                        let k = twins[rng.below(twins.len())];
                        anchor_ders.insert(0, ders[k].clone());
                        log.push(format!("failing twin anchor first: {}", cases::CERTIFICATES[k].name));
                    }
                }
            }
            3 => {
                // The anchor rule itself (round 2): a certificate whose own signature is
                // bad (or does not fit its issuer's key), as the only anchor where it
                // has the name and key of a received certificate's issuer, otherwise
                // pinned as the server's certificate.
                let own: Vec<&str> = bad.iter().filter(|(_, k)| OWN_SIGNATURE.contains(k)).map(|(l, _)| *l).collect();
                let pick = own[rng.below(own.len())];
                let k = cases::CERTIFICATES.iter().position(|c| c.name == pick).unwrap_or(0);
                let issues_one = chain.iter().filter_map(|d| generated(ders, d)).any(|c| c.issuer_id == cases::CERTIFICATES[k].subject_id);
                if !issues_one {
                    chain = alloc::vec![ders[k].clone()];
                }
                anchor_ders = alloc::vec![ders[k].clone()];
                log.push(format!("only anchor {} (own signature refused){}", pick, if issues_one { "" } else { ", pinned" }));
            }
            0 => {
                let k = rng.below(ders.len());
                anchor_ders.push(ders[k].clone());
                log.push(format!("anchor added: {}", cases::CERTIFICATES[k].name));
            }
            1 | 2 => {
                // Near-valid: an alternative anchor with the name and key of a received
                // certificate or of its real issuer (same-key variants, bad-signature
                // copies, pinned certificates).
                if let Some(me) = chain.get(rng.below(chain.len().max(1))).and_then(|d| generated(ders, d)) {
                    let mut alternatives: Vec<usize> = (0..ders.len()).filter(|&i| cases::CERTIFICATES[i].subject_id == me.issuer_id || cases::CERTIFICATES[i].subject_id == me.subject_id).collect();
                    // The received certificate itself (pinning) as often as all the others.
                    if let Some(own) = cases::CERTIFICATES.iter().position(|c| c.name == me.name) {
                        let others = alternatives.len().max(1);
                        alternatives.extend(core::iter::repeat_n(own, others));
                    }
                    if !alternatives.is_empty() {
                        // First in the file, or the only anchor: path building tries
                        // anchors in file order, so it is the one tried.
                        let k = alternatives[rng.below(alternatives.len())];
                        if rng.below(2) == 0 {
                            anchor_ders.clear();
                        }
                        anchor_ders.insert(0, ders[k].clone());
                        log.push(format!("alternative anchor first: {}", cases::CERTIFICATES[k].name));
                    }
                }
            }
            _ => {}
        }
        let refs: Vec<&[u8]> = chain.iter().map(|d| d.as_slice()).collect();
        let anchor_refs: Vec<&[u8]> = anchor_ders.iter().map(|d| d.as_slice()).collect();
        let Ok(anchors) = TrustAnchors::from_der(&anchor_refs) else { continue };
        let host = if rng.below(4) != 0 { case.host.as_bytes() } else { hosts[rng.below(hosts.len())] };
        let Ok(name) = ServerName::parse(host) else { continue };
        let time = if rng.below(4) != 0 { case.time } else { case.time + (rng.next() % 200_000_000) as i64 - 100_000_000 };
        let a = verify_server(&refs, &anchors, &name, UnixTime(time));
        let b = verify_server(&refs, &anchors, &name, UnixTime(time));
        let dump = |problem: &str| {
            let list: Vec<String> = chain.iter().map(|d| dump_certificate(ders, d)).collect();
            let anchor_list: Vec<String> = anchor_ders.iter().map(|d| dump_certificate(ders, d)).collect();
            Failure(format!("{}: case {}, mutations {:?}, certificates {:?}, anchors {:?}, host {:?}, time {}", problem, case.name, log, list, anchor_list, core::str::from_utf8(host), time))
        };
        if a.as_ref().err() != b.as_ref().err() || a.is_ok() != b.is_ok() {
            return Err(dump("validation not deterministic"));
        }
        if a.is_ok() {
            n.mutated += 1;
            let list: Vec<Option<&cases::Cert>> = chain.iter().map(|d| generated(ders, d)).collect();
            let Some(anchor_meta) = anchor_ders.iter().map(|d| generated(ders, d)).collect::<Option<Vec<&cases::Cert>>>() else {
                return Err(dump("accepted with a changed anchor"));
            };
            match explained(&list, &anchor_meta, host, time, &bad) {
                None => return Err(dump("accepted chain has no explanation")),
                Some(e) => {
                    n.other_anchor += usize::from(!case.anchors.contains(&e.anchor));
                    n.own_signature += usize::from(bad.iter().any(|(l, k)| *l == e.anchor && OWN_SIGNATURE.contains(k)));
                    n.ignored += usize::from(e.ignored > 0);
                    n.ignored_changed += usize::from(e.ignored_changed > 0);
                    n.later_anchor += usize::from(e.later_anchor);
                }
            }
        }
    }
    if count >= 1000 {
        let low = [(n.mutated, 30, "accepted-chain oracle"), (n.other_anchor, 30, "at another anchor"), (n.own_signature, 30, "at an anchor with a bad own signature"), (n.ignored, 30, "with ignored certificates"), (n.ignored_changed, 100, "with ignored changed bytes"), (n.later_anchor, 150, "at a later matching anchor")];
        if let Some((got, per, what)) = low.iter().find(|(got, per, _)| *got < minimum(count, *per)) {
            return Err(Failure(format!("chain oracle {} exercised only {} times (minimum {})", what, got, minimum(count, *per))));
        }
    }
    Ok(n)
}

/// (files loaded, of which with skipped blocks)
fn anchor_family(rng: &mut Rng, count: usize, ders: &[Vec<u8>]) -> Result<(usize, usize), Failure> {
    let labels = ["CERTIFICATE", "PRIVATE KEY", "X509 CRL", "CERTIFICATE ", "certificate"];
    let mut loaded = 0usize;
    let mut with_skipped = 0usize;
    for _ in 0..count {
        let mut text = String::new();
        for _ in 0..1 + rng.below(3) {
            if rng.below(3) == 0 {
                text.push_str("comment line\n");
            }
            let label = if rng.below(10) == 0 { labels[rng.below(labels.len())] } else { "CERTIFICATE" };
            let eol = if rng.below(4) == 0 { "\r\n" } else { "\n" };
            text.push_str(&anchor_cases::pem(label, &ders[rng.below(ders.len())], eol));
        }
        let mut bytes = text.into_bytes();
        for _ in 0..rng.below(4) {
            let n = bytes.len().max(1);
            match rng.below(6) {
                0 => {
                    let i = rng.below(n);
                    if let Some(b) = bytes.get_mut(i) {
                        let set = b"A=+/-\r\n \0\xffz9";
                        *b = set[rng.below(set.len())];
                    }
                }
                1 => bytes.truncate(rng.below(n)),
                2 => {
                    let i = rng.below(n).min(bytes.len());
                    bytes.insert(i, b'\n');
                }
                3 => {
                    let i = rng.below(n);
                    if i < bytes.len() {
                        bytes.remove(i);
                    }
                }
                4 => {
                    let i = rng.below(n * 8);
                    if let Some(b) = bytes.get_mut(i / 8) {
                        *b ^= 1 << (i % 8);
                    }
                }
                _ => {
                    // Double a line.
                    let i = rng.below(n).min(bytes.len());
                    let end = bytes[i..].iter().position(|&b| b == b'\n').map(|p| i + p + 1).unwrap_or(bytes.len());
                    let line = Vec::from(&bytes[i..end]);
                    for (k, b) in line.into_iter().enumerate() {
                        bytes.insert(end + k, b);
                    }
                }
            }
        }
        match TrustAnchors::from_pem(&bytes) {
            Ok(l) => {
                let (a, skipped) = l.into_parts();
                loaded += 1;
                if a.is_empty() || a.len() > sloptls::limits::MAX_ANCHORS {
                    return Err(fail("anchor count out of range", &bytes));
                }
                for i in 0..a.len() {
                    match a.get(i) {
                        Some(d) if Certificate::parse(d).is_ok() => {}
                        _ => return Err(fail("loaded anchor does not parse", &bytes)),
                    }
                }
                // Owners' answer to A: every CERTIFICATE block is either an anchor or
                // skipped, and a skipped one is reported at its BEGIN line. A file that
                // loads has no BEGIN line inside a block, so the exact BEGIN lines
                // count the blocks.
                let lines: Vec<&[u8]> = bytes.strip_suffix(b"\n").unwrap_or(&bytes).split(|&b| b == b'\n').map(|l| l.strip_suffix(b"\r").unwrap_or(l)).collect();
                let begin = |l: &[u8]| l == b"-----BEGIN CERTIFICATE-----";
                if lines.iter().filter(|l| begin(l)).count() != a.len() + skipped.len() {
                    return Err(fail("anchors and skipped blocks do not add up to the blocks", &bytes));
                }
                for s in &skipped {
                    if s.kind.message().is_empty() || !lines.get(s.line.wrapping_sub(1)).is_some_and(|l| begin(l)) {
                        return Err(fail("skipped block not reported at its BEGIN line", &bytes));
                    }
                }
                with_skipped += usize::from(!skipped.is_empty());
            }
            Err(e) => {
                if e.kind.message().is_empty() {
                    return Err(fail("error without message", &bytes));
                }
            }
        }
    }
    Ok((loaded, with_skipped))
}

fn ipv6_text(rng: &mut Rng, a: &[u8; 16]) -> String {
    let groups: Vec<u16> = (0..8).map(|i| u16::from_be_bytes([a[2 * i], a[2 * i + 1]])).collect();
    let upper = rng.below(2) == 0;
    let fmt = |g: u16, pad: bool| {
        let s = if pad { format!("{:04x}", g) } else { format!("{:x}", g) };
        if upper { s.to_uppercase() } else { s }
    };
    let pad = rng.below(3) == 0;
    match rng.below(3) {
        0 => groups.iter().map(|g| fmt(*g, pad)).collect::<Vec<_>>().join(":"),
        1 => {
            // Compress a random run of zero groups if there is one.
            let start = rng.below(8);
            let mut end = start;
            while end < 8 && groups[end] == 0 {
                end += 1;
            }
            if end == start {
                return groups.iter().map(|g| fmt(*g, pad)).collect::<Vec<_>>().join(":");
            }
            let head: Vec<String> = groups[..start].iter().map(|g| fmt(*g, pad)).collect();
            let tail: Vec<String> = groups[end..].iter().map(|g| fmt(*g, pad)).collect();
            format!("{}::{}", head.join(":"), tail.join(":"))
        }
        _ => {
            let head: Vec<String> = groups[..6].iter().map(|g| fmt(*g, pad)).collect();
            format!("{}:{}.{}.{}.{}", head.join(":"), a[12], a[13], a[14], a[15])
        }
    }
}

fn host_family(rng: &mut Rng, count: usize) -> Result<usize, Failure> {
    let alphabet = b"abcxyzABZ019-.-.:[]*%_\0\xc3\xbc\xff";
    let mut dns = 0usize;
    for i in 0..count {
        let host: Vec<u8> = if i % 2 == 0 {
            // Labels of letters, digits and hyphens, sometimes upper case or overlong.
            let ldh = b"abcxyzABCXYZ0189-";
            let mut h = Vec::new();
            for l in 0..1 + rng.below(5) {
                if l > 0 {
                    h.push(b'.');
                }
                let n = if rng.below(40) == 0 { 60 + rng.below(8) } else { 1 + rng.below(12) };
                h.extend((0..n).map(|_| ldh[rng.below(ldh.len())]));
            }
            h
        } else {
            let len = rng.below(if i % 50 == 1 { 300 } else { 40 });
            (0..len).map(|_| alphabet[rng.below(alphabet.len())]).collect()
        };
        let parsed = ServerName::parse(&host);
        if parsed != ServerName::parse(&host) {
            return Err(fail("host parse not deterministic", &host));
        }
        if let Ok(ServerName::Dns(d)) = parsed {
            dns += 1;
            let b = d.as_bytes();
            if b.iter().any(|c| c.is_ascii_uppercase()) || !b.eq_ignore_ascii_case(&host) {
                return Err(fail("parsed DNS name is not the lower-cased input", &host));
            }
            if !dns_matches(&host, b) {
                return Err(fail("a valid name does not match itself", &host));
            }
            let san = tlv(0x82, &host);
            if matches(&san, &ServerName::Dns(d)) != Ok(true) {
                return Err(fail("GeneralNames self match failed", &host));
            }
            // Wildcard: "*." + the name after its first label matches iff it has two labels.
            if let Some(dot) = b.iter().position(|&c| c == b'.') {
                let mut w = Vec::from(&b"*."[..]);
                w.extend_from_slice(&b[dot + 1..]);
                let two = b[dot + 1..].contains(&b'.');
                if dns_matches(&w, b) != two {
                    return Err(fail("wildcard rule", &host));
                }
            }
        }
        // Random presented names never panic and never match an invalid reference.
        let presented: Vec<u8> = (0..rng.below(40)).map(|_| alphabet[rng.below(alphabet.len())]).collect();
        let ldh_or_star = |c: &u8| c.is_ascii_alphanumeric() || *c == b'-' || *c == b'.' || *c == b'*';
        if dns_matches(&presented, &host) && !presented.iter().all(ldh_or_star) {
            return Err(fail("invalid presented name matched", &presented));
        }
        // IP round trips.
        let mut a6 = [0u8; 16];
        for b in a6.iter_mut() {
            *b = if rng.below(3) == 0 { 0 } else { rng.byte() };
        }
        let text = ipv6_text(rng, &a6);
        let bracketed = rng.below(2) == 0;
        let text = if bracketed { format!("[{}]", text) } else { text };
        if ServerName::parse(text.as_bytes()) != Ok(ServerName::Ipv6(a6)) {
            return Err(fail("IPv6 round trip", text.as_bytes()));
        }
        let a4 = [rng.byte(), rng.byte(), rng.byte(), rng.byte()];
        let t4 = format!("{}.{}.{}.{}", a4[0], a4[1], a4[2], a4[3]);
        if ServerName::parse(t4.as_bytes()) != Ok(ServerName::Ipv4(a4)) {
            return Err(fail("IPv4 round trip", t4.as_bytes()));
        }
    }
    Ok(dns)
}

fn sloptls_fuzz(args: sloplibc::args::Args) -> i32 {
    let mut args = args;
    let _ = args.next();
    let (Some(seed), Some(count)) = (args.next().and_then(parse_number), args.next().and_then(parse_number)) else {
        errln!("usage: sloptls-fuzz SEED COUNT [tls]").ok();
        return 2;
    };
    let count = count as usize;
    let names: Vec<&str> = cases::CERTIFICATES.iter().map(|c| c.name).collect();
    let ders: Vec<Vec<u8>> = names.iter().map(|n| cert(n)).collect();
    let anchor_list: Vec<&[u8]> = ["root", "rsa-root", "p384-root", "ed-root"].iter().map(|n| &ders[names.iter().position(|x| x == n).unwrap_or(0)][..]).collect();
    let anchors = TrustAnchors::from_der(&anchor_list).unwrap_or_default();
    // The seed as given (before fix round 2 it was `seed | 1`, so each even seed ran the
    // stream of the odd one after it); 0 would stop xorshift, so it maps to a constant.
    let mut rng = Rng(if seed == 0 { 0x9e37_79b9_7f4a_7c15 } else { seed });
    // "tls" as a third argument runs only the TLS families (count / 4 handshakes).
    let tls_only = args.next() == Some(&b"tls"[..]);
    let result = (|| -> Result<String, Failure> {
        if tls_only {
            let tls = tls_fuzz::run(&mut rng, count / 4)?;
            return Ok(format!("tls only: {} handshakes, {} post-handshake inputs: {}", count / 4, count / 16, tls.summary()));
        }
        let (parsed, verified, verified_other) = x509_family(&mut rng, count, &names, &ders, &anchors)?;
        let c = chain_family(&mut rng, count, &ders)?;
        let (loaded, with_skipped) = anchor_family(&mut rng, count, &ders)?;
        let dns = host_family(&mut rng, count)?;
        // The anchor-file and host oracles must run often enough too.
        if count >= 1000 && (loaded < minimum(count, 10) || with_skipped < minimum(count, 50) || dns < minimum(count, 10)) {
            return Err(Failure(format!("anchor-file oracle exercised {} times ({} with skipped blocks), DNS-name oracle {} times", loaded, with_skipped, dns)));
        }
        let tls = tls_fuzz::run(&mut rng, count / 4)?;
        Ok(format!(
            "x509 {} inputs ({} parsed; signature oracle {} times, {} over another generated certificate), chains {} ({} unchanged cases accepted; accepted-chain oracle {} times, {} at an anchor the case did not list, {} at an anchor whose own signature is refused, {} with certificates ignored after the anchor point, {} of them changed bytes, {} at a matching anchor after one that failed), anchor files {} ({} loaded, {} of them with skipped blocks), hosts {} ({} DNS names) + {} IPv4/IPv6 round trips, {} tls handshakes and {} post-handshake inputs: {}",
            count, parsed, verified, verified_other, count, c.unchanged, c.mutated, c.other_anchor, c.own_signature, c.ignored, c.ignored_changed, c.later_anchor, count, loaded, with_skipped, count, dns, 2 * count, count / 4, count / 16, tls.summary()
        ))
    })();
    match result {
        Ok(summary) => {
            outln!("sloptls-fuzz: PASS (seed {:#x}; {})", seed, summary).ok();
            0
        }
        Err(Failure(what)) => {
            errln!("sloptls-fuzz: FAIL (seed {:#x}): {}", seed, what).ok();
            1
        }
    }
}
