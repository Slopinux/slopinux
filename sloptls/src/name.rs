//! Distinguished names (RFC 5280 section 4.1.2.4).
//!
//! `Name ::= SEQUENCE OF RelativeDistinguishedName`,
//! `RelativeDistinguishedName ::= SET SIZE (1..MAX) OF AttributeTypeAndValue`,
//! `AttributeTypeAndValue ::= SEQUENCE { type OID, value ANY }`.
//!
//! Names are checked for structure and kept as their encoded bytes. Chaining compares
//! the encodings byte for byte (D-115): two names match only when their DER encodings
//! are identical. RFC 5280 section 7.1 allows a wider comparison (case-insensitive
//! matching after string preparation); this library does not do it. Attribute values
//! are not interpreted: any single DER value is accepted, and its string type and
//! characters are not checked. The components of each SET OF must be in the ascending
//! order DER requires (X.690 11.6).

use crate::der::{self, tag, Reader};
use crate::error::{ErrorKind, Limit};
use crate::limits;

/// X.690 11.6: SET OF components compared as octet strings, the shorter padded at the
/// end with zero bytes.
fn set_of_order(a: &[u8], b: &[u8]) -> core::cmp::Ordering {
    let n = a.len().max(b.len());
    for i in 0..n {
        let x = a.get(i).copied().unwrap_or(0);
        let y = b.get(i).copied().unwrap_or(0);
        if x != y {
            return x.cmp(&y);
        }
    }
    core::cmp::Ordering::Equal
}

/// Checks a Name given as its SEQUENCE contents. Returns true when it is empty.
pub fn check_name(content: &[u8]) -> Result<bool, ErrorKind> {
    let mut r = Reader::new(content);
    let mut rdns = 0usize;
    while !r.is_empty() {
        rdns += 1;
        if rdns > limits::MAX_NAME_RDNS {
            return Err(ErrorKind::TooLarge(Limit::NameRdns));
        }
        let mut set = r.nested(tag::SET)?;
        if set.is_empty() {
            return Err(ErrorKind::Malformed("empty relative distinguished name"));
        }
        let mut previous: Option<&[u8]> = None;
        let mut attributes = 0usize;
        while !set.is_empty() {
            attributes += 1;
            if attributes > limits::MAX_RDN_ATTRIBUTES {
                return Err(ErrorKind::TooLarge(Limit::RdnAttributes));
            }
            let atv = set.read(tag::SEQUENCE)?;
            let mut a = Reader::new(atv.content);
            der::oid(a.content(tag::OID)?)?;
            a.read_any()?;
            a.finish()?;
            if let Some(p) = previous {
                if set_of_order(p, atv.encoded) == core::cmp::Ordering::Greater {
                    return Err(ErrorKind::Malformed("SET OF not in DER order"));
                }
            }
            previous = Some(atv.encoded);
        }
    }
    Ok(rdns == 0)
}
