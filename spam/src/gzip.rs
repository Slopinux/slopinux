//! RFC 1952 gzip, implemented from the specification (no external runtime).
//! All members and optional headers are checked; output limits apply to their sum.
//! CRC32 detects corruption; package authenticity requires a separate signature.
use crate::{deflate, deflate_write};
use alloc::vec::Vec;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    Truncated,
    Header,
    HeaderCrc,
    DataCrc,
    Size,
    TrailingData,
    OutputLimit,
    BlockType,
    StoredLength,
    BadTree,
    BadCode,
    BadRepeat,
    MissingEnd,
    BadDistance,
}
/// IEEE CRC32, reflected polynomial of RFC 1952 section 2.3.1.
pub fn crc32(bytes: &[u8]) -> u32 {
    let mut crc = !0u32;
    for &byte in bytes {
        crc ^= u32::from(byte);
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xedb8_8320 & 0u32.wrapping_sub(crc & 1));
        }
    }
    !crc
}
fn take<'a>(input: &'a [u8], pos: &mut usize, n: usize) -> Result<&'a [u8], Error> {
    let end = pos.checked_add(n).ok_or(Error::Truncated)?;
    let bytes = input.get(*pos..end).ok_or(Error::Truncated)?;
    *pos = end;
    Ok(bytes)
}
fn u32le(input: &[u8], pos: &mut usize) -> Result<u32, Error> {
    let b = take(input, pos, 4)?;
    Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
}
/// Decode a complete gzip file, including concatenated members. Empty input and
/// bytes after the last member are errors. No output exceeds `limit`, regardless
/// of the untrusted ISIZE field (which is only modulo 2^32 in gzip).
pub fn decode(input: &[u8], limit: usize) -> Result<Vec<u8>, Error> {
    let mut pos = 0;
    let mut out = Vec::new();
    loop {
        let start = pos;
        let h = take(input, &mut pos, 10)?;
        if h[..3] != [31, 139, 8] || h[3] & 0xe0 != 0 {
            return Err(if start == 0 {
                Error::Header
            } else {
                Error::TrailingData
            });
        }
        if h[3] & 4 != 0 {
            let b = take(input, &mut pos, 2)?;
            let n = usize::from(u16::from_le_bytes([b[0], b[1]]));
            take(input, &mut pos, n)?;
        }
        for flag in [8, 16] {
            if h[3] & flag != 0 {
                while take(input, &mut pos, 1)?[0] != 0 {}
            }
        }
        if h[3] & 2 != 0 {
            let crc = crc32(&input[start..pos]) as u16;
            let b = take(input, &mut pos, 2)?;
            if crc != u16::from_le_bytes([b[0], b[1]]) {
                return Err(Error::HeaderCrc);
            }
        }
        let (data, used) = deflate::decode(&input[pos..], limit - out.len())?;
        pos += used;
        if u32le(input, &mut pos)? != crc32(&data) {
            return Err(Error::DataCrc);
        }
        if u32le(input, &mut pos)? != data.len() as u32 {
            return Err(Error::Size);
        }
        out.extend_from_slice(&data);
        if pos == input.len() {
            return Ok(out);
        }
    }
}
/// Produce one deterministic member: no filename, comment or timestamp, OS=255.
pub fn encode(input: &[u8]) -> Vec<u8> {
    let mut out = alloc::vec![31, 139, 8, 0, 0, 0, 0, 0, 0, 255];
    out.extend_from_slice(&deflate_write::encode(input));
    out.extend_from_slice(&crc32(input).to_le_bytes());
    out.extend_from_slice(&(input.len() as u32).to_le_bytes());
    out
}
