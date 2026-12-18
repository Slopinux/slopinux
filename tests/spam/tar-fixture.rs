//! Test-only tar writer for hand-made and generated archives (D-129). Not a SPAM
//! feature: it writes exactly the fields it is given, valid or not, so tests can
//! build every malformed case. Written from the POSIX ustar layout.
use alloc::format;
use alloc::vec::Vec;

pub(super) const BLOCK: usize = 512;

#[derive(Clone, Copy)]
pub(super) struct H<'a> {
    pub name: &'a [u8],
    pub kind: u8,
    pub mode: u32,
    pub size: u64,
    pub link: &'a [u8],
    pub prefix: &'a [u8],
    pub gnu: bool,
}

pub(super) const FILE: H<'static> = H { name: b"", kind: b'0', mode: 0o644, size: 0, link: b"", prefix: b"", gnu: false };

pub(super) fn h(name: &[u8], kind: u8, mode: u32) -> H<'_> {
    H { name, kind, mode, ..FILE }
}

/// Zero-padded octal of `width - 1` digits and a NUL.
pub(super) fn octal(field: &mut [u8], value: u64) {
    let text = format!("{:0width$o}", value, width = field.len() - 1);
    let bytes = text.as_bytes();
    let n = bytes.len().min(field.len());
    field[..n].copy_from_slice(&bytes[bytes.len() - n..]);
    if n < field.len() {
        field[n] = 0;
    }
}

fn put(field: &mut [u8], value: &[u8]) {
    let n = value.len().min(field.len());
    field[..n].copy_from_slice(&value[..n]);
}

/// Recompute the unsigned checksum of a header block.
pub(super) fn fix_checksum(block: &mut [u8]) {
    block[148..156].copy_from_slice(b"        ");
    let sum: u64 = block.iter().map(|&b| u64::from(b)).sum();
    let text = format!("{:06o}\0 ", sum);
    block[148..156].copy_from_slice(text.as_bytes());
}

pub(super) fn header(h: &H) -> [u8; BLOCK] {
    let mut b = [0u8; BLOCK];
    put(&mut b[..100], h.name);
    octal(&mut b[100..108], u64::from(h.mode));
    octal(&mut b[108..116], 0);
    octal(&mut b[116..124], 0);
    octal(&mut b[124..136], h.size);
    octal(&mut b[136..148], 0);
    b[156] = h.kind;
    put(&mut b[157..257], h.link);
    if h.gnu {
        b[257..265].copy_from_slice(b"ustar  \0");
    } else {
        b[257..263].copy_from_slice(b"ustar\0");
        b[263..265].copy_from_slice(b"00");
        put(&mut b[345..500], h.prefix);
    }
    put(&mut b[265..297], b"root");
    put(&mut b[297..329], b"root");
    fix_checksum(&mut b);
    b
}

/// A header, its data and the padding to a whole block.
pub(super) fn entry(out: &mut Vec<u8>, h: &H, data: &[u8]) {
    out.extend_from_slice(&header(h));
    out.extend_from_slice(data);
    out.resize(out.len().div_ceil(BLOCK) * BLOCK, 0);
}

pub(super) fn file(out: &mut Vec<u8>, name: &[u8], mode: u32, data: &[u8]) {
    entry(out, &H { name, mode, size: data.len() as u64, ..FILE }, data);
}

pub(super) fn dir(out: &mut Vec<u8>, name: &[u8]) {
    entry(out, &h(name, b'5', 0o755), b"");
}

pub(super) fn link(out: &mut Vec<u8>, name: &[u8], kind: u8, target: &[u8]) {
    entry(out, &H { link: target, ..h(name, kind, 0o777) }, b"");
}

/// One pax record with its self-including decimal length.
pub(super) fn record(key: &[u8], value: &[u8]) -> Vec<u8> {
    let rest = key.len() + value.len() + 3; // space, '=', line feed
    let mut length = rest + 1;
    while format!("{}", length).len() + rest != length {
        length += 1;
    }
    let mut r = format!("{} ", length).into_bytes();
    r.extend_from_slice(key);
    r.push(b'=');
    r.extend_from_slice(value);
    r.push(b'\n');
    r
}

/// An extended header (`x`, or `g` when global) holding `data` as given.
pub(super) fn pax_raw(out: &mut Vec<u8>, kind: u8, data: &[u8]) {
    entry(out, &H { size: data.len() as u64, ..h(b"PaxHeader", kind, 0o644) }, data);
}

pub(super) fn pax(out: &mut Vec<u8>, kind: u8, records: &[(&[u8], &[u8])]) {
    let mut data = Vec::new();
    for (k, v) in records {
        data.extend_from_slice(&record(k, v));
    }
    pax_raw(out, kind, &data);
}

/// A GNU long name (`L`) or long link name (`K`) header with `data` as given.
pub(super) fn long(out: &mut Vec<u8>, kind: u8, data: &[u8]) {
    entry(out, &H { size: data.len() as u64, gnu: true, ..h(b"././@LongLink", kind, 0o644) }, data);
}

/// The end-of-archive marker: two zero blocks.
pub(super) fn finish(out: &mut Vec<u8>) {
    out.resize(out.len() + 2 * BLOCK, 0);
}
