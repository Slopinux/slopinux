//! Certificate extensions (RFC 5280 section 4.2).
//!
//! Processed, with their values checked strictly: basicConstraints (4.2.1.9),
//! keyUsage (4.2.1.3), extendedKeyUsage (4.2.1.12) and subjectAltName (4.2.1.6).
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

/// Checks GeneralNames (a non-empty SEQUENCE OF GeneralName with known tags) and
/// returns its contents. Entry values are checked only where validation reads them
/// (host name matching, in [`crate::host`]); a registeredID must be an OID.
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
        let t = r.read_any()?;
        match t.tag {
            GN_OTHER_NAME | GN_RFC822 | GN_DNS | GN_X400 | GN_EDI_PARTY | GN_URI | GN_IP => {}
            GN_DIRECTORY => {
                let name = der::single(t.content, tag::SEQUENCE)?;
                crate::name::check_name(name.content)?;
            }
            GN_REGISTERED_ID => {
                der::oid(t.content)?;
            }
            _ => return Err(ErrorKind::Malformed("GeneralName")),
        }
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
