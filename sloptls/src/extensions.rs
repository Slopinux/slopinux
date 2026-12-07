//! Certificate extensions (RFC 5280 section 4.2).
//!
//! Processed, with their values checked strictly: basicConstraints (4.2.1.9),
//! keyUsage (4.2.1.3), extendedKeyUsage (4.2.1.12) and subjectAltName (4.2.1.6, every
//! GeneralName form checked, see [`general_name`]).
//! Recognised and always refused by validation: nameConstraints (owners' answer 3),
//! policyConstraints, policyMappings and inhibitAnyPolicy (policy processing is not
//! implemented). certificatePolicies is ignored when non-critical (without policy
//! constraints it cannot change the outcome of RFC 5280 section 6) and refused when
//! critical. Every other extension is ignored when non-critical and refused when
//! critical. An extension may appear only once.

use crate::der::{self, tag, Reader};
use crate::error::{ErrorKind, Limit};
use crate::limits;
use crate::oid;

/// keyUsage bits (RFC 5280 4.2.1.3), as returned by [`der::named_bits`].
pub const KU_DIGITAL_SIGNATURE: u16 = 1 << 0;
pub const KU_KEY_CERT_SIGN: u16 = 1 << 5;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct BasicConstraints {
    pub ca: bool,
    /// pathLenConstraint, clamped to 255 (chains are far shorter).
    pub path_len: Option<u8>,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ExtendedKeyUsage {
    pub server_auth: bool,
    pub any: bool,
}

/// The extensions of one certificate, as far as validation needs them.
#[derive(Clone, Copy, Debug, Default)]
pub struct Extensions<'a> {
    pub basic_constraints: Option<BasicConstraints>,
    pub key_usage: Option<u16>,
    pub extended_key_usage: Option<ExtendedKeyUsage>,
    /// The contents of the GeneralNames SEQUENCE, already checked.
    pub subject_alt_name: Option<&'a [u8]>,
    pub subject_alt_name_critical: bool,
    pub name_constraints: bool,
    pub policy_processing: bool,
    pub unknown_critical: bool,
}

fn basic_constraints(value: &[u8]) -> Result<BasicConstraints, ErrorKind> {
    let mut r = der::single(value, tag::SEQUENCE).map(|t| Reader::new(t.content))?;
    let ca = match r.optional(tag::BOOLEAN)? {
        None => false,
        Some(t) => {
            if !der::boolean(t.content)? {
                // DEFAULT FALSE must be omitted in DER.
                return Err(ErrorKind::Malformed("basicConstraints cA encoded as FALSE"));
            }
            true
        }
    };
    let path_len = match r.optional(tag::INTEGER)? {
        None => None,
        Some(t) => {
            if !ca {
                return Err(ErrorKind::Malformed("pathLenConstraint without cA"));
            }
            let n = der::unsigned_integer(t.content)?;
            // Clamp: any length beyond 255 permits more than MAX_CHAIN anyway.
            Some(if n.len() > 1 { 255 } else { n[0] })
        }
    };
    r.finish()?;
    Ok(BasicConstraints { ca, path_len })
}

fn key_usage(value: &[u8]) -> Result<u16, ErrorKind> {
    let bits = der::named_bits(der::single(value, tag::BIT_STRING)?.content)?;
    if bits == 0 || bits >> 9 != 0 {
        return Err(ErrorKind::Malformed("keyUsage"));
    }
    Ok(bits)
}

fn extended_key_usage(value: &[u8]) -> Result<ExtendedKeyUsage, ErrorKind> {
    let mut r = der::single(value, tag::SEQUENCE).map(|t| Reader::new(t.content))?;
    if r.is_empty() {
        return Err(ErrorKind::Malformed("empty extendedKeyUsage"));
    }
    let mut eku = ExtendedKeyUsage::default();
    let mut count = 0usize;
    while !r.is_empty() {
        count += 1;
        if count > limits::MAX_EXTENDED_KEY_USAGES {
            return Err(ErrorKind::TooLarge(Limit::ExtendedKeyUsages));
        }
        match der::oid(r.content(tag::OID)?)? {
            oid::KP_SERVER_AUTH => eku.server_auth = true,
            oid::ANY_EXTENDED_KEY_USAGE => eku.any = true,
            _ => {}
        }
    }
    Ok(eku)
}

/// GeneralName tags (RFC 5280 4.2.1.6; IMPLICIT tagging, so primitive or constructed
/// as the underlying type is).
pub const GN_OTHER_NAME: u8 = tag::context_constructed(0);
pub const GN_RFC822: u8 = tag::context_primitive(1);
pub const GN_DNS: u8 = tag::context_primitive(2);
pub const GN_X400: u8 = tag::context_constructed(3);
pub const GN_DIRECTORY: u8 = tag::context_constructed(4);
pub const GN_EDI_PARTY: u8 = tag::context_constructed(5);
pub const GN_URI: u8 = tag::context_primitive(6);
pub const GN_IP: u8 = tag::context_primitive(7);
pub const GN_REGISTERED_ID: u8 = tag::context_primitive(8);

/// A dNSName in the preferred name syntax (RFC 5280 4.2.1.6; RFC 1034 3.5 as RFC 1123
/// 2.1 relaxed it): labels of letters, digits and hyphens, 1 to 63 bytes, not starting
/// or ending with a hyphen, at most 253 bytes in all, no trailing dot. The leftmost
/// label may instead be exactly `*` (the only wildcard form RFC 9525 6.3 can match).
pub fn valid_dns_name(name: &[u8]) -> bool {
    let fixed = name.strip_prefix(b"*.").unwrap_or(name);
    name.len() <= limits::MAX_HOST_NAME
        && fixed.split(|&b| b == b'.').all(|label| {
            !label.is_empty()
                && label.len() <= limits::MAX_LABEL
                && label.iter().all(|&b| b.is_ascii_alphanumeric() || b == b'-')
                && label[0] != b'-'
                && label[label.len() - 1] != b'-'
        })
}

/// Visible ASCII (0x21-0x7e): IA5String without control characters and spaces.
fn visible_ascii(text: &[u8]) -> bool {
    text.iter().all(|&b| (0x21..=0x7e).contains(&b))
}

/// An rfc822Name as a subjectAltName holds it (a Mailbox, RFC 5280 4.2.1.6): visible
/// ASCII with exactly one `@` and text on both sides of it.
fn valid_rfc822_name(name: &[u8]) -> bool {
    let mut parts = name.split(|&b| b == b'@');
    let (Some(local), Some(domain), None) = (parts.next(), parts.next(), parts.next()) else {
        return false;
    };
    visible_ascii(name) && !local.is_empty() && !domain.is_empty()
}

/// A uniformResourceIdentifier (RFC 5280 4.2.1.6: not relative, with a scheme and a
/// scheme-specific part; RFC 3986 3.1): visible ASCII; a scheme of a letter followed by
/// letters, digits, `+`, `-` or `.`; a colon; at least one byte after it.
fn valid_uri(uri: &[u8]) -> bool {
    let Some(colon) = uri.iter().position(|&b| b == b':') else {
        return false;
    };
    let scheme = &uri[..colon];
    visible_ascii(uri)
        && scheme.first().is_some_and(u8::is_ascii_alphabetic)
        && scheme.iter().all(|&b| b.is_ascii_alphanumeric() || b == b'+' || b == b'-' || b == b'.')
        && colon + 1 < uri.len()
}

/// `[n]` EXPLICIT DirectoryString (RFC 5280 4.1.2.4 and 4.2.1.6): one TeletexString,
/// PrintableString, UniversalString, UTF8String or BMPString, not empty. The
/// characters are not interpreted.
fn directory_string(content: &[u8]) -> Result<(), ErrorKind> {
    let mut r = Reader::new(content);
    let s = r.read_any()?;
    r.finish()?;
    match s.tag {
        0x13 | 0x14 | 0x0c | 0x1c | 0x1e if !s.content.is_empty() => Ok(()),
        _ => Err(ErrorKind::Malformed("subjectAltName ediPartyName")),
    }
}

/// Checks one GeneralName of a subjectAltName (RFC 5280 4.2.1.6). Every form is checked
/// when the certificate is parsed, so an entry that is not well formed refuses the
/// certificate and is never silently skipped when names are matched (review of PR
/// #123, P2):
/// - otherName `[0]`: a type OBJECT IDENTIFIER, then `[0]` holding exactly one DER
///   value (not interpreted);
/// - rfc822Name `[1]`: [`valid_rfc822_name`];
/// - dNSName `[2]`: [`valid_dns_name`];
/// - x400Address `[3]`: the ORAddress components in order: a SEQUENCE, then optionally a
///   SEQUENCE and a SET (their contents are not interpreted);
/// - directoryName `[4]`: exactly one Name, checked as the subject is, not empty;
/// - ediPartyName `[5]`: an optional `[0]` and a required `[1]`, each one non-empty
///   DirectoryString;
/// - uniformResourceIdentifier `[6]`: [`valid_uri`];
/// - iPAddress `[7]`: exactly 4 (IPv4) or 16 (IPv6) bytes;
/// - registeredID `[8]`: an OBJECT IDENTIFIER.
///
/// Any other tag, or a known tag with the wrong constructed bit, is refused.
fn general_name(t: &der::Tlv<'_>) -> Result<(), ErrorKind> {
    let bad = |form| Err(ErrorKind::Malformed(form));
    match t.tag {
        GN_OTHER_NAME => {
            let mut r = Reader::new(t.content);
            der::oid(r.content(tag::OID)?)?;
            let mut value = r.nested(tag::context_constructed(0))?;
            r.finish()?;
            value.read_any()?;
            value.finish()?;
        }
        GN_RFC822 if !valid_rfc822_name(t.content) => return bad("subjectAltName rfc822Name"),
        GN_DNS if !valid_dns_name(t.content) => return bad("subjectAltName dNSName"),
        GN_URI if !valid_uri(t.content) => return bad("subjectAltName uniformResourceIdentifier"),
        GN_RFC822 | GN_DNS | GN_URI => {}
        GN_X400 => {
            let mut r = Reader::new(t.content);
            r.read(tag::SEQUENCE)?;
            r.optional(tag::SEQUENCE)?;
            r.optional(tag::SET)?;
            r.finish()?;
        }
        GN_DIRECTORY => {
            let name = der::single(t.content, tag::SEQUENCE)?;
            if crate::name::check_name(name.content)? {
                return bad("subjectAltName directoryName empty");
            }
        }
        GN_EDI_PARTY => {
            let mut r = Reader::new(t.content);
            if let Some(assigner) = r.optional(tag::context_constructed(0))? {
                directory_string(assigner.content)?;
            }
            directory_string(r.content(tag::context_constructed(1))?)?;
            r.finish()?;
        }
        GN_IP if t.content.len() != 4 && t.content.len() != 16 => {
            return bad("subjectAltName iPAddress not 4 or 16 bytes")
        }
        GN_IP => {}
        GN_REGISTERED_ID => {
            der::oid(t.content)?;
        }
        _ => return bad("subjectAltName GeneralName tag"),
    }
    Ok(())
}

/// Checks GeneralNames (a SEQUENCE OF GeneralName with at least one entry, RFC 5280
/// 4.2.1.6, each checked by [`general_name`]) and returns its contents.
fn subject_alt_name(value: &[u8]) -> Result<&[u8], ErrorKind> {
    let seq = der::single(value, tag::SEQUENCE)?;
    let mut r = Reader::new(seq.content);
    if r.is_empty() {
        return Err(ErrorKind::Malformed("empty subjectAltName"));
    }
    let mut count = 0usize;
    while !r.is_empty() {
        count += 1;
        if count > limits::MAX_SUBJECT_ALT_NAMES {
            return Err(ErrorKind::TooLarge(Limit::SubjectAltNames));
        }
        general_name(&r.read_any()?)?;
    }
    Ok(seq.content)
}

/// Parses the contents of the `[3]` extensions field.
pub fn parse(content: &[u8]) -> Result<Extensions<'_>, ErrorKind> {
    let mut r = der::single(content, tag::SEQUENCE).map(|t| Reader::new(t.content))?;
    if r.is_empty() {
        return Err(ErrorKind::Malformed("empty extensions"));
    }
    let mut ext = Extensions::default();
    let mut seen: [&[u8]; limits::MAX_EXTENSIONS] = [&[]; limits::MAX_EXTENSIONS];
    let mut count = 0usize;
    while !r.is_empty() {
        if count == limits::MAX_EXTENSIONS {
            return Err(ErrorKind::TooLarge(Limit::Extensions));
        }
        let mut e = r.nested(tag::SEQUENCE)?;
        let id = der::oid(e.content(tag::OID)?)?;
        let critical = match e.optional(tag::BOOLEAN)? {
            None => false,
            Some(t) => {
                if !der::boolean(t.content)? {
                    return Err(ErrorKind::Malformed("extension critical encoded as FALSE"));
                }
                true
            }
        };
        let value = e.content(tag::OCTET_STRING)?;
        e.finish()?;
        // At most MAX_EXTENSIONS entries: the pairwise check is bounded by a constant.
        if seen[..count].contains(&id) {
            return Err(ErrorKind::DuplicateExtension);
        }
        seen[count] = id;
        count += 1;
        match id {
            oid::BASIC_CONSTRAINTS => ext.basic_constraints = Some(basic_constraints(value)?),
            oid::KEY_USAGE => ext.key_usage = Some(key_usage(value)?),
            oid::EXT_KEY_USAGE => ext.extended_key_usage = Some(extended_key_usage(value)?),
            oid::SUBJECT_ALT_NAME => {
                ext.subject_alt_name = Some(subject_alt_name(value)?);
                ext.subject_alt_name_critical = critical;
            }
            oid::NAME_CONSTRAINTS => ext.name_constraints = true,
            oid::POLICY_CONSTRAINTS | oid::POLICY_MAPPINGS | oid::INHIBIT_ANY_POLICY => {
                ext.policy_processing = true
            }
            oid::CERTIFICATE_POLICIES => {
                if critical {
                    ext.policy_processing = true;
                }
            }
            _ => {
                if critical {
                    ext.unknown_critical = true;
                }
            }
        }
    }
    Ok(ext)
}
