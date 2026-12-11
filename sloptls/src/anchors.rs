//! Trust anchors from a PEM file the user names (owners' decision D-094: no CA
//! certificates are shipped; `--ca FILE` in the package manager, part 5).
//!
//! The file format is RFC 7468's textual encoding of certificates, read strictly:
//! - Lines end in LF or CRLF. Outside a block, every line that is not a well-formed
//!   `-----BEGIN LABEL-----` or `-----END LABEL-----` boundary is explanatory text and is
//!   ignored (RFC 7468 section 2), separators of dashes or `=` and `#` comments included;
//!   a well-formed END line there is an error. Inside a block the rules are strict.
//! - A block is `-----BEGIN CERTIFICATE-----`, base64 lines, `-----END CERTIFICATE-----`,
//!   each boundary exactly so (no leading or trailing blanks).
//! - Any other label refuses the whole file: a private key label (any label ending in
//!   `PRIVATE KEY`) with [`AnchorErrorKind::PrivateKey`], others with
//!   [`AnchorErrorKind::UnexpectedLabel`]. The error carries only a line number, never
//!   the file's contents.
//! - Base64 (RFC 4648 section 4) only of the standard alphabet, padding only at the
//!   end, unused bits zero, no blanks or empty lines inside a block, no headers.
//! - A CERTIFICATE block whose bytes [`Certificate::parse`] refuses (not strict DER, a
//!   profile rule such as a zero or negative serial number, or larger than
//!   [`MAX_CERTIFICATE_LEN`]) is skipped, and reported with the line of its BEGIN
//!   boundary and the reason (owners' answer to D-115 question A, 2026-12-07); the other
//!   certificates are used. A file in which every certificate is skipped is refused
//!   ([`AnchorErrorKind::NoUsableCertificate`]): the result is never an empty trust
//!   set. Everything else above (labels, boundaries, base64) is about the file, not one
//!   certificate, and still refuses the whole file.
//! - At least one certificate, at most [`MAX_ANCHORS`] CERTIFICATE blocks (skipped ones
//!   included, so the list of skipped blocks is bounded too), a file of at most
//!   [`MAX_ANCHOR_FILE`] bytes.
//!
//! [`TrustAnchors::from_pem`] returns a [`LoadedAnchors`]: the anchors come out only
//! together with the skipped blocks ([`LoadedAnchors::into_parts`]), so a caller that
//! does not show the warnings has to discard them explicitly.
//!
//! Every certificate in the file is a trust anchor, self-signed or not. Its self
//! signature is not verified (RFC 5280 6.1.1 (d) takes the anchor's name and key as
//! given); what validation checks on anchors is listed in `path.rs`.

use alloc::vec::Vec;

use crate::cert::Certificate;
use crate::error::{ErrorKind, Limit};
use crate::limits::{MAX_ANCHORS, MAX_ANCHOR_FILE, MAX_CERTIFICATE_LEN};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AnchorErrorKind {
    FileTooLarge,
    NoCertificates,
    TooManyCertificates,
    /// A PEM block whose label ends in "PRIVATE KEY".
    PrivateKey,
    /// A PEM block with a label other than CERTIFICATE.
    UnexpectedLabel,
    /// Inside a block, a line starting with "-----" that is not a well-formed boundary.
    BadBoundary,
    EndWithoutBegin,
    BeginInsideBlock,
    /// An END boundary whose label differs from its BEGIN.
    LabelMismatch,
    /// The file ends inside a block.
    Unterminated,
    BadBase64,
    /// Every CERTIFICATE block was skipped; the kind is why the first one was (the
    /// error's line is that block's BEGIN line).
    NoUsableCertificate(ErrorKind),
}

/// An error in a trust-anchor file, with the 1-based line it was found on (0 when it
/// is about the whole file).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AnchorError {
    pub kind: AnchorErrorKind,
    pub line: usize,
}

impl AnchorErrorKind {
    pub fn message(self) -> &'static str {
        match self {
            AnchorErrorKind::FileTooLarge => "trust-anchor file is too large",
            AnchorErrorKind::NoCertificates => "trust-anchor file contains no certificate",
            AnchorErrorKind::TooManyCertificates => "trust-anchor file contains too many certificates",
            AnchorErrorKind::PrivateKey => "trust-anchor file contains a private key; it must hold certificates only",
            AnchorErrorKind::UnexpectedLabel => "trust-anchor file contains a PEM block that is not a certificate",
            AnchorErrorKind::BadBoundary => "malformed PEM boundary line",
            AnchorErrorKind::EndWithoutBegin => "PEM END line without a BEGIN line",
            AnchorErrorKind::BeginInsideBlock => "PEM BEGIN line inside a block",
            AnchorErrorKind::LabelMismatch => "PEM END label differs from the BEGIN label",
            AnchorErrorKind::Unterminated => "PEM block without an END line",
            AnchorErrorKind::BadBase64 => "invalid base64 in a PEM block",
            AnchorErrorKind::NoUsableCertificate(_) => "no certificate in the trust-anchor file can be used",
        }
    }
}

/// A CERTIFICATE block of the anchor file that was skipped because the certificate
/// parser refused it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SkippedAnchor {
    /// The 1-based line of the block's BEGIN boundary.
    pub line: usize,
    /// Why the certificate was refused; [`ErrorKind::message`] explains it.
    pub kind: ErrorKind,
}

/// What [`TrustAnchors::from_pem`] read: the anchors and the skipped blocks.
#[must_use = "the skipped certificates must be shown to the user (LoadedAnchors::into_parts)"]
#[derive(Clone, Debug)]
pub struct LoadedAnchors {
    anchors: TrustAnchors,
    skipped: Vec<SkippedAnchor>,
}

impl LoadedAnchors {
    /// The skipped blocks, in file order (at most [`MAX_ANCHORS`]).
    pub fn skipped(&self) -> &[SkippedAnchor] {
        &self.skipped
    }

    /// The anchors (never empty) and the skipped blocks. There is no way to take the
    /// anchors alone: a caller that does not report the skipped blocks discards them
    /// by name.
    pub fn into_parts(self) -> (TrustAnchors, Vec<SkippedAnchor>) {
        (self.anchors, self.skipped)
    }
}

/// One trust anchor: its DER encoding and a copy of its encoded subject.
#[derive(Clone, Debug)]
pub(crate) struct Anchor {
    pub der: Vec<u8>,
    pub subject: Vec<u8>,
}

/// The trust anchors validation may end a path at.
#[derive(Clone, Debug, Default)]
pub struct TrustAnchors {
    anchors: Vec<Anchor>,
}

fn base64_value(c: u8) -> Option<u8> {
    match c {
        b'A'..=b'Z' => Some(c - b'A'),
        b'a'..=b'z' => Some(c - b'a' + 26),
        b'0'..=b'9' => Some(c - b'0' + 52),
        b'+' => Some(62),
        b'/' => Some(63),
        _ => None,
    }
}

/// One base64 quartet: its three bytes and how many of them it encodes (3, 2 or 1), or
/// `None` if it breaks a rule that holds for every quartet: the standard alphabet, at
/// most two pad characters and only at its end, the unused bits under the padding
/// zero. Padding only in the last quartet of a block is the caller's rule.
fn quartet(quad: &[u8; 4]) -> Option<([u8; 3], usize)> {
    let pad = quad.iter().rev().take_while(|&&c| c == b'=').count();
    if pad > 2 {
        return None;
    }
    let mut v = [0u8; 4];
    for (slot, &c) in v.iter_mut().zip(&quad[..4 - pad]) {
        *slot = base64_value(c)?;
    }
    if (pad == 1 && v[2] & 0x03 != 0) || (pad == 2 && v[1] & 0x0f != 0) {
        return None;
    }
    let n = (u32::from(v[0]) << 18) | (u32::from(v[1]) << 12) | (u32::from(v[2]) << 6) | u32::from(v[3]);
    let b = n.to_be_bytes();
    Some(([b[1], b[2], b[3]], 3 - pad))
}

/// Strict base64 decoding of the concatenated lines of one block.
pub fn base64_decode(text: &[u8]) -> Option<Vec<u8>> {
    if text.is_empty() || !text.len().is_multiple_of(4) {
        return None;
    }
    let mut out = Vec::new();
    out.try_reserve_exact(text.len() / 4 * 3).ok()?;
    let groups = text.len() / 4;
    // The length is a multiple of 4: no remainder.
    for (g, quad) in text.as_chunks::<4>().0.iter().enumerate() {
        let (bytes, len) = quartet(quad)?;
        if len < 3 && g + 1 != groups {
            return None;
        }
        out.extend_from_slice(&bytes[..len]);
    }
    Some(out)
}

/// The rules of [`base64_decode`], checked as the text arrives and without keeping the
/// decoded bytes: for a block larger than a certificate may be, which is skipped, but
/// whose base64 must still be valid, or it refuses the file like any other block
/// (maintainer's review of PR #123, P3).
#[derive(Clone, Copy, Debug, Default)]
struct Base64Check {
    quad: [u8; 4],
    filled: usize,
    quartets: usize,
    /// A quartet with padding was seen: it has to be the last.
    padded: bool,
    bad: bool,
}

impl Base64Check {
    fn feed(&mut self, text: &[u8]) {
        for &c in text {
            if self.bad || self.padded {
                self.bad = true;
                return;
            }
            self.quad[self.filled] = c;
            self.filled += 1;
            if self.filled == 4 {
                self.filled = 0;
                self.quartets += 1;
                match quartet(&self.quad) {
                    Some((_, len)) => self.padded = len < 3,
                    None => self.bad = true,
                }
            }
        }
    }

    /// Whether everything fed is valid base64: not empty, whole quartets only.
    fn valid(&self) -> bool {
        !self.bad && self.filled == 0 && self.quartets > 0
    }
}

const BEGIN: &[u8] = b"-----BEGIN ";
const END: &[u8] = b"-----END ";
const DASHES: &[u8] = b"-----";

/// The label of a boundary line `prefix LABEL-----`, if the line has that form.
fn boundary_label<'a>(line: &'a [u8], prefix: &[u8]) -> Option<&'a [u8]> {
    let rest = line.strip_prefix(prefix)?;
    let label = rest.strip_suffix(DASHES)?;
    // RFC 7468 labels: printable ASCII without '-' at the ends, single spaces inside.
    let printable = label.iter().all(|&b| (0x21..=0x7e).contains(&b) || b == b' ');
    if label.is_empty() || !printable || label.starts_with(b"-") || label.ends_with(b"-") || label.starts_with(b" ") || label.ends_with(b" ") {
        return None;
    }
    Some(label)
}

impl TrustAnchors {
    /// Reads a PEM trust-anchor file (see the module documentation).
    pub fn from_pem(file: &[u8]) -> Result<LoadedAnchors, AnchorError> {
        let fail = |kind, line| Err(AnchorError { kind, line });
        if file.len() > MAX_ANCHOR_FILE {
            return fail(AnchorErrorKind::FileTooLarge, 0);
        }
        let mut anchors = TrustAnchors::default();
        let mut skipped: Vec<SkippedAnchor> = Vec::new();
        // Inside a block: the BEGIN line number, the base64 collected so far, and,
        // once the block is larger than a certificate may be, the check of its base64
        // that replaces collecting it.
        let mut block: Option<(usize, Vec<u8>, Option<Base64Check>)> = None;
        let mut line_no = 0usize;
        // A file ending in a newline has an empty last piece: not a line.
        let body = file.strip_suffix(b"\n").unwrap_or(file);
        for raw in body.split(|&b| b == b'\n') {
            line_no += 1;
            let line = raw.strip_suffix(b"\r").unwrap_or(raw);
            match &mut block {
                None => {
                    // Outside a block only a well-formed boundary line counts; anything
                    // else, dashed separators included, is text (RFC 7468 section 2).
                    if boundary_label(line, END).is_some() {
                        return fail(AnchorErrorKind::EndWithoutBegin, line_no);
                    }
                    let Some(label) = boundary_label(line, BEGIN) else {
                        continue;
                    };
                    if label.ends_with(b"PRIVATE KEY") {
                        return fail(AnchorErrorKind::PrivateKey, line_no);
                    }
                    if label != b"CERTIFICATE" {
                        return fail(AnchorErrorKind::UnexpectedLabel, line_no);
                    }
                    if anchors.anchors.len() + skipped.len() == MAX_ANCHORS {
                        return fail(AnchorErrorKind::TooManyCertificates, line_no);
                    }
                    block = Some((line_no, Vec::new(), None));
                }
                Some((begin, text, oversize)) => {
                    if line.starts_with(DASHES) {
                        if line.starts_with(BEGIN) {
                            return fail(AnchorErrorKind::BeginInsideBlock, line_no);
                        }
                        let Some(label) = boundary_label(line, END) else {
                            return fail(AnchorErrorKind::BadBoundary, line_no);
                        };
                        if label != b"CERTIFICATE" {
                            return fail(AnchorErrorKind::LabelMismatch, line_no);
                        }
                        let begin = *begin;
                        if let Some(check) = oversize {
                            if !check.valid() {
                                return fail(AnchorErrorKind::BadBase64, line_no);
                            }
                            skipped.push(SkippedAnchor { line: begin, kind: ErrorKind::TooLarge(Limit::CertificateSize) });
                        } else {
                            let Some(der) = base64_decode(text) else {
                                return fail(AnchorErrorKind::BadBase64, line_no);
                            };
                            if let Err(kind) = anchors.push(der) {
                                skipped.push(SkippedAnchor { line: begin, kind });
                            }
                        }
                        block = None;
                        continue;
                    }
                    if line.is_empty() || !line.iter().all(|&c| base64_value(c).is_some() || c == b'=') {
                        return fail(AnchorErrorKind::BadBase64, line_no);
                    }
                    if let Some(check) = oversize {
                        check.feed(line);
                        continue;
                    }
                    // Base64 of a certificate at the size limit, rounded up to whole
                    // groups: a larger block is skipped without collecting it, but its
                    // base64 is still checked in full, from its first line on.
                    if text.len() + line.len() > MAX_CERTIFICATE_LEN.div_ceil(3) * 4 {
                        let mut check = Base64Check::default();
                        check.feed(text);
                        check.feed(line);
                        *oversize = Some(check);
                        *text = Vec::new();
                        continue;
                    }
                    if text.try_reserve(line.len()).is_err() {
                        return fail(AnchorErrorKind::FileTooLarge, line_no);
                    }
                    text.extend_from_slice(line);
                }
            }
        }
        if let Some((begin, _, _)) = block {
            return fail(AnchorErrorKind::Unterminated, begin);
        }
        if anchors.anchors.is_empty() {
            return match skipped.first() {
                Some(s) => fail(AnchorErrorKind::NoUsableCertificate(s.kind), s.line),
                None => fail(AnchorErrorKind::NoCertificates, 0),
            };
        }
        Ok(LoadedAnchors { anchors, skipped })
    }

    /// Builds anchors from DER certificates (for callers that already hold them, and
    /// for tests). Fails with the index of the first certificate that does not parse.
    pub fn from_der(certificates: &[&[u8]]) -> Result<TrustAnchors, (usize, ErrorKind)> {
        if certificates.len() > MAX_ANCHORS {
            return Err((MAX_ANCHORS, ErrorKind::TooLarge(Limit::Anchors)));
        }
        let mut anchors = TrustAnchors::default();
        for (i, der) in certificates.iter().enumerate() {
            anchors.push(Vec::from(*der)).map_err(|k| (i, k))?;
        }
        Ok(anchors)
    }

    fn push(&mut self, der: Vec<u8>) -> Result<(), ErrorKind> {
        let subject = Vec::from(Certificate::parse(&der)?.subject());
        self.anchors.push(Anchor { der, subject });
        Ok(())
    }

    pub fn len(&self) -> usize {
        self.anchors.len()
    }

    pub fn is_empty(&self) -> bool {
        self.anchors.is_empty()
    }

    /// The DER encoding of anchor `i`.
    pub fn get(&self, i: usize) -> Option<&[u8]> {
        self.anchors.get(i).map(|a| a.der.as_slice())
    }

    /// The anchor whose DER encoding is exactly `der`.
    pub(crate) fn exact(&self, der: &[u8]) -> Option<&Anchor> {
        self.anchors.iter().find(|a| a.der == der)
    }

    /// The anchors whose encoded subject is exactly `name`, in file order.
    pub(crate) fn with_subject<'s>(&'s self, name: &'s [u8]) -> impl Iterator<Item = &'s Anchor> + 's {
        self.anchors.iter().filter(move |a| a.subject == name)
    }
}
