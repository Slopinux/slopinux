//! The TLS presentation language (RFC 8446 section 3) for reading and writing
//! handshake messages: big-endian integers of 1, 2 and 3 bytes and vectors with a 1-,
//! 2- or 3-byte length prefix.
//!
//! The [`Reader`] never copies and never allocates; every length it reads is checked
//! against the bytes that remain before anything is taken, so a hostile length can
//! only end in [`Short`]. The writer patches length prefixes after the content is
//! written; the content of a prefix too small for it is a bug in this crate and makes
//! the writer report [`Short`] too.

use alloc::vec::Vec;

/// A read past the end of the input, or a vector length that does not fit.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Short;

/// A cursor over a byte slice.
#[derive(Clone, Copy, Debug)]
pub struct Reader<'a> {
    data: &'a [u8],
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Reader<'a> {
        Reader { data }
    }

    pub fn is_empty(&self) -> bool {
        self.data.is_empty()
    }

    pub fn remaining(&self) -> usize {
        self.data.len()
    }

    /// The next `n` bytes.
    pub fn bytes(&mut self, n: usize) -> Result<&'a [u8], Short> {
        if n > self.data.len() {
            return Err(Short);
        }
        let (head, tail) = self.data.split_at(n);
        self.data = tail;
        Ok(head)
    }

    pub fn u8(&mut self) -> Result<u8, Short> {
        Ok(self.bytes(1)?[0])
    }

    pub fn u16(&mut self) -> Result<u16, Short> {
        let b = self.bytes(2)?;
        Ok(u16::from(b[0]) << 8 | u16::from(b[1]))
    }

    pub fn u24(&mut self) -> Result<usize, Short> {
        let b = self.bytes(3)?;
        Ok(usize::from(b[0]) << 16 | usize::from(b[1]) << 8 | usize::from(b[2]))
    }

    pub fn u32(&mut self) -> Result<u32, Short> {
        let b = self.bytes(4)?;
        Ok(u32::from(b[0]) << 24 | u32::from(b[1]) << 16 | u32::from(b[2]) << 8 | u32::from(b[3]))
    }

    /// A vector with a 1-byte length.
    pub fn vec8(&mut self) -> Result<&'a [u8], Short> {
        let n = usize::from(self.u8()?);
        self.bytes(n)
    }

    /// A vector with a 2-byte length.
    pub fn vec16(&mut self) -> Result<&'a [u8], Short> {
        let n = usize::from(self.u16()?);
        self.bytes(n)
    }

    /// A vector with a 3-byte length.
    pub fn vec24(&mut self) -> Result<&'a [u8], Short> {
        let n = self.u24()?;
        self.bytes(n)
    }

    /// Succeeds only if every byte was read.
    pub fn finish(&self) -> Result<(), Short> {
        if self.data.is_empty() {
            Ok(())
        } else {
            Err(Short)
        }
    }
}

/// Appends TLS encodings to a byte vector.
pub struct Writer<'a> {
    pub out: &'a mut Vec<u8>,
}

impl<'a> Writer<'a> {
    pub fn new(out: &'a mut Vec<u8>) -> Writer<'a> {
        Writer { out }
    }

    pub fn u8(&mut self, v: u8) {
        self.out.push(v);
    }

    pub fn u16(&mut self, v: u16) {
        self.out.extend_from_slice(&v.to_be_bytes());
    }

    pub fn u24(&mut self, v: usize) {
        self.out.extend_from_slice(&[(v >> 16) as u8, (v >> 8) as u8, v as u8]);
    }

    pub fn bytes(&mut self, b: &[u8]) {
        self.out.extend_from_slice(b);
    }

    /// Starts a vector whose length prefix has `width` bytes (1, 2 or 3); returns the
    /// position for [`Writer::end`].
    pub fn begin(&mut self, width: usize) -> (usize, usize) {
        let at = self.out.len();
        self.out.resize(at + width, 0);
        (at, width)
    }

    /// Writes the length of the vector started at `start`.
    pub fn end(&mut self, start: (usize, usize)) -> Result<(), Short> {
        let (at, width) = start;
        let len = self.out.len() - at - width;
        if (width < 3 && len >> (8 * width) != 0) || len >> 24 != 0 {
            return Err(Short);
        }
        for i in 0..width {
            self.out[at + i] = (len >> (8 * (width - 1 - i))) as u8;
        }
        Ok(())
    }
}
