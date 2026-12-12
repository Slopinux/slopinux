//! A strict DER reader (ITU-T X.690 sections 8 and 10), written for X.509.
//!
//! Everything it reads is hostile. The reader never copies and never allocates: a
//! [`Reader`] walks a byte slice and hands out sub-slices of it. It accepts only the
//! distinguished encoding:
//!
//! - identifiers in the low-tag-number form (tag numbers 0 to 30); the caller names the
//!   exact identifier byte it expects, so class and the constructed bit are checked too;
//! - definite lengths only, in the shortest form: the short form below 128, otherwise
//!   the long form with 1 to 4 length bytes, no leading zero byte, and at least 128;
//! - contents that fit inside the enclosing value, and no bytes left over where a
//!   structure ends ([`Reader::finish`]).
//!
//! The value helpers check the rest of DER for the types X.509 uses: minimal INTEGERs,
//! BOOLEAN only 0x00/0xFF, BIT STRING unused bits, NULL, and OBJECT IDENTIFIER
//! sub-identifiers. Time values are in [`crate::time`].
//!
//! Nothing here recurses: every structure is read by code that knows its fixed shape.

/// Why a DER value was refused. The certificate parser maps every variant to a
/// malformed-certificate error; the variants exist so the tests can check the reason.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum DerError {
    /// The input ended inside an identifier, a length or a value.
    Truncated,
    /// A high tag number (identifier low bits 0x1f), which X.509 never uses.
    HighTagNumber,
    /// Not the identifier the structure requires here.
    UnexpectedTag,
    /// The indefinite length form (0x80), which DER forbids.
    IndefiniteLength,
    /// A long-form length that is not the shortest, or longer than 4 bytes.
    NonMinimalLength,
    /// Bytes left over after a structure that must end.
    TrailingData,
    /// An INTEGER that is empty or has a redundant leading byte.
    BadInteger,
    /// An INTEGER that must be non-negative (or positive) and is not, or is too large.
    IntegerRange,
    /// A BOOLEAN that is not exactly one byte 0x00 or 0xFF.
    BadBoolean,
    /// A NULL with content.
    BadNull,
    /// A BIT STRING with a bad unused-bits count or non-zero unused bits.
    BadBitString,
    /// An OBJECT IDENTIFIER that is empty, not minimally encoded, ends inside a
    /// sub-identifier, or exceeds the arc limits.
    BadOid,
    /// A time value that is not exactly as RFC 5280 section 4.1.2.5 allows.
    BadTime,
}

/// Identifier bytes used by X.509 (universal class unless noted).
pub mod tag {
    pub const BOOLEAN: u8 = 0x01;
    pub const INTEGER: u8 = 0x02;
    pub const BIT_STRING: u8 = 0x03;
    pub const OCTET_STRING: u8 = 0x04;
    pub const NULL: u8 = 0x05;
    pub const OID: u8 = 0x06;
    pub const UTC_TIME: u8 = 0x17;
    pub const GENERALIZED_TIME: u8 = 0x18;
    pub const SEQUENCE: u8 = 0x30;
    pub const SET: u8 = 0x31;
    /// Context-specific, constructed `[n]`.
    pub const fn context_constructed(n: u8) -> u8 {
        0xa0 | n
    }
    /// Context-specific, primitive `[n]`.
    pub const fn context_primitive(n: u8) -> u8 {
        0x80 | n
    }
}

/// One encoded value: its identifier byte, its contents, and the whole encoding
/// (identifier, length and contents) as it appeared in the input.
#[derive(Clone, Copy, Debug)]
pub struct Tlv<'a> {
    pub tag: u8,
    pub content: &'a [u8],
    pub encoded: &'a [u8],
}

/// A cursor over a byte slice. Reading never panics: every index is checked.
#[derive(Clone, Copy, Debug)]
pub struct Reader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Reader<'a> {
        Reader { data, pos: 0 }
    }

    /// True when every byte has been read.
    pub fn is_empty(&self) -> bool {
        self.pos >= self.data.len()
    }

    /// The identifier byte of the next value, if there is one.
    pub fn peek_tag(&self) -> Option<u8> {
        self.data.get(self.pos).copied()
    }

    /// Fails unless every byte has been read.
    pub fn finish(&self) -> Result<(), DerError> {
        if self.is_empty() {
            Ok(())
        } else {
            Err(DerError::TrailingData)
        }
    }

    fn byte(&mut self) -> Result<u8, DerError> {
        let b = *self.data.get(self.pos).ok_or(DerError::Truncated)?;
        self.pos += 1;
        Ok(b)
    }

    /// Reads the next value of any identifier.
    pub fn read_any(&mut self) -> Result<Tlv<'a>, DerError> {
        let start = self.pos;
        let tag = self.byte()?;
        if tag & 0x1f == 0x1f {
            return Err(DerError::HighTagNumber);
        }
        let first = self.byte()?;
        let length = if first < 0x80 {
            usize::from(first)
        } else if first == 0x80 {
            return Err(DerError::IndefiniteLength);
        } else {
            let count = usize::from(first & 0x7f);
            if count > 4 {
                return Err(DerError::NonMinimalLength);
            }
            let mut value: usize = 0;
            for i in 0..count {
                let b = self.byte()?;
                if i == 0 && b == 0 {
                    return Err(DerError::NonMinimalLength);
                }
                // At most 4 bytes: fits in usize on the 64-bit target, never overflows.
                value = (value << 8) | usize::from(b);
            }
            if value < 0x80 {
                return Err(DerError::NonMinimalLength);
            }
            value
        };
        let remaining = self.data.len() - self.pos;
        if length > remaining {
            return Err(DerError::Truncated);
        }
        let content = &self.data[self.pos..self.pos + length];
        self.pos += length;
        Ok(Tlv {
            tag,
            content,
            encoded: &self.data[start..self.pos],
        })
    }

    /// Reads the next value, which must have identifier `tag`.
    pub fn read(&mut self, tag: u8) -> Result<Tlv<'a>, DerError> {
        match self.peek_tag() {
            None => Err(DerError::Truncated),
            Some(t) if t != tag => Err(DerError::UnexpectedTag),
            Some(_) => self.read_any(),
        }
    }

    /// The contents of the next value, which must have identifier `tag`.
    pub fn content(&mut self, tag: u8) -> Result<&'a [u8], DerError> {
        Ok(self.read(tag)?.content)
    }

    /// A reader over the contents of the next value with identifier `tag`.
    pub fn nested(&mut self, tag: u8) -> Result<Reader<'a>, DerError> {
        Ok(Reader::new(self.content(tag)?))
    }

    /// Reads the value with identifier `tag` if it comes next, else nothing.
    pub fn optional(&mut self, tag: u8) -> Result<Option<Tlv<'a>>, DerError> {
        if self.peek_tag() == Some(tag) {
            Ok(Some(self.read_any()?))
        } else {
            Ok(None)
        }
    }
}

/// Reads `data` as exactly one value with identifier `tag` and nothing after it.
pub fn single(data: &[u8], tag: u8) -> Result<Tlv<'_>, DerError> {
    let mut r = Reader::new(data);
    let tlv = r.read(tag)?;
    r.finish()?;
    Ok(tlv)
}

/// Checks the minimal two's-complement encoding of INTEGER contents (X.690 8.3.2).
pub fn integer(content: &[u8]) -> Result<&[u8], DerError> {
    match content {
        [] => Err(DerError::BadInteger),
        [0x00, b, ..] if *b < 0x80 => Err(DerError::BadInteger),
        [0xff, b, ..] if *b >= 0x80 => Err(DerError::BadInteger),
        _ => Ok(content),
    }
}

/// The magnitude of a non-negative INTEGER: the contents without the sign byte DER adds
/// when the top bit would otherwise be set. Zero is the single byte 0x00.
pub fn unsigned_integer(content: &[u8]) -> Result<&[u8], DerError> {
    let content = integer(content)?;
    if content[0] & 0x80 != 0 {
        return Err(DerError::IntegerRange);
    }
    if content.len() > 1 && content[0] == 0 {
        Ok(&content[1..])
    } else {
        Ok(content)
    }
}

/// A non-negative INTEGER that fits in a u64.
pub fn small_unsigned(content: &[u8]) -> Result<u64, DerError> {
    let magnitude = unsigned_integer(content)?;
    if magnitude.len() > 8 {
        return Err(DerError::IntegerRange);
    }
    Ok(magnitude.iter().fold(0u64, |v, b| (v << 8) | u64::from(*b)))
}

/// BOOLEAN contents (X.690 11.1): exactly 0x00 (false) or 0xFF (true).
pub fn boolean(content: &[u8]) -> Result<bool, DerError> {
    match content {
        [0x00] => Ok(false),
        [0xff] => Ok(true),
        _ => Err(DerError::BadBoolean),
    }
}

/// NULL contents: empty.
pub fn null(content: &[u8]) -> Result<(), DerError> {
    if content.is_empty() {
        Ok(())
    } else {
        Err(DerError::BadNull)
    }
}

/// A BIT STRING holding whole bytes (keys, signatures): unused-bits count 0.
pub fn octet_aligned_bits(content: &[u8]) -> Result<&[u8], DerError> {
    match content {
        [0, rest @ ..] => Ok(rest),
        _ => Err(DerError::BadBitString),
    }
}

/// A BIT STRING of any length (X.690 8.6.2.2, 11.2.1): the unused-bits count is 0 to 7,
/// 0 when there are no bits, and the unused bits of the last byte are zero.
pub fn bit_string(content: &[u8]) -> Result<(), DerError> {
    match content.split_first() {
        Some((0, _)) => Ok(()),
        Some((&unused, [.., last])) if unused <= 7 && last & ((1u8 << unused) - 1) == 0 => Ok(()),
        _ => Err(DerError::BadBitString),
    }
}

/// A BIT STRING with a named bit list (X.690 11.2.2): the unused-bits count is 0 to 7,
/// the unused bits are zero, and trailing zero bits are removed, so the last bit is 1.
/// Returns the bits as an integer with the first named bit (bit 0) in the lowest
/// position; at most 16 bits are accepted (keyUsage has 9).
pub fn named_bits(content: &[u8]) -> Result<u16, DerError> {
    let (&unused, bytes) = content.split_first().ok_or(DerError::BadBitString)?;
    if unused > 7 || bytes.len() > 2 {
        return Err(DerError::BadBitString);
    }
    let Some(&last) = bytes.last() else {
        return if unused == 0 { Ok(0) } else { Err(DerError::BadBitString) };
    };
    // The lowest used bit of the last byte must be 1 and every unused bit 0.
    if last & ((1u8 << unused) - 1) != 0 || last & (1u8 << unused) == 0 {
        return Err(DerError::BadBitString);
    }
    let mut bits: u16 = 0;
    for (i, byte) in bytes.iter().enumerate() {
        for j in 0..8 {
            if byte & (0x80 >> j) != 0 {
                bits |= 1 << (i * 8 + j);
            }
        }
    }
    Ok(bits)
}

/// Limits on OBJECT IDENTIFIERs: content length and the size of one arc. Arcs up to
/// 128 bits are accepted (UUID-based OIDs under 2.25 need that much).
pub const MAX_OID_LENGTH: usize = 64;
pub const MAX_OID_ARC_BYTES: usize = 19;

/// Checks OBJECT IDENTIFIER contents (X.690 8.19): at least one sub-identifier, each in
/// the shortest base-128 form (no leading 0x80 byte), the last byte of the contents
/// ends a sub-identifier, and each arc fits in 128 bits. The value is compared as bytes
/// by the callers, which is exact because DER has one encoding per OID.
pub fn oid(content: &[u8]) -> Result<&[u8], DerError> {
    if content.is_empty() || content.len() > MAX_OID_LENGTH {
        return Err(DerError::BadOid);
    }
    let mut arc_start = true;
    let mut arc_len = 0usize;
    for &b in content {
        if arc_start && b == 0x80 {
            return Err(DerError::BadOid);
        }
        arc_len += 1;
        // 19 groups of 7 bits hold 133 bits; the first group may then use 2 bits.
        if arc_len > MAX_OID_ARC_BYTES {
            return Err(DerError::BadOid);
        }
        if b & 0x80 == 0 {
            arc_start = true;
            arc_len = 0;
        } else {
            arc_start = false;
        }
    }
    if !arc_start {
        return Err(DerError::BadOid);
    }
    // A 19-byte arc must not exceed 128 bits: its first group holds at most 2 bits.
    let mut i = 0;
    while i < content.len() {
        let start = i;
        while content[i] & 0x80 != 0 {
            i += 1;
        }
        if i + 1 - start == MAX_OID_ARC_BYTES && content[start] & 0x7f > 0x03 {
            return Err(DerError::BadOid);
        }
        i += 1;
    }
    Ok(content)
}
