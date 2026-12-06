//! RFC 1951 decoder. Input is a slice; output growth is bounded by the caller.
//! Canonical Huffman trees are represented by counts and sorted symbols, not an
//! allocation whose size depends on an attacker-controlled lookup-table width.
use crate::gzip::Error;
use alloc::vec::Vec;

pub(crate) const LENGTH: [usize; 29] = [
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131,
    163, 195, 227, 258,
];
pub(crate) const LENGTH_BITS: [u8; 29] = [
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
];
pub(crate) const DISTANCE: [usize; 30] = [
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
    2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
];
pub(crate) const DISTANCE_BITS: [u8; 30] = [
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13,
    13,
];

struct Bits<'a> {
    data: &'a [u8],
    byte: usize,
    bit: u8,
}
impl Bits<'_> {
    fn read(&mut self, n: u8) -> Result<u32, Error> {
        let mut v = 0;
        for i in 0..n {
            let b = *self.data.get(self.byte).ok_or(Error::Truncated)?;
            v |= u32::from((b >> self.bit) & 1) << i;
            self.bit += 1;
            if self.bit == 8 {
                self.byte += 1;
                self.bit = 0;
            }
        }
        Ok(v)
    }
    fn align(&mut self) {
        if self.bit != 0 {
            self.byte += 1;
            self.bit = 0;
        }
    }
}
struct Tree {
    counts: [u16; 16],
    symbols: Vec<u16>,
}
impl Tree {
    // Incomplete trees are invalid, except a single one-bit literal/distance
    // code. An empty distance tree is allowed until a length actually uses it.
    fn new(lengths: &[u8], code_lengths: bool) -> Result<Self, Error> {
        let mut counts = [0u16; 16];
        for &n in lengths {
            if n > 15 {
                return Err(Error::BadTree);
            }
            if n != 0 {
                counts[n as usize] += 1;
            }
        }
        let mut free = 1i32;
        for &count in &counts[1..] {
            free = free * 2 - i32::from(count);
            if free < 0 {
                return Err(Error::BadTree);
            }
        }
        let total: usize = counts.iter().map(|&n| usize::from(n)).sum();
        if free != 0 && (code_lengths || (total != 0 && !(total == 1 && counts[1] == 1))) {
            return Err(Error::BadTree);
        }
        let mut symbols = Vec::with_capacity(total);
        for n in 1..=15 {
            for (s, &length) in lengths.iter().enumerate() {
                if usize::from(length) == n {
                    symbols.push(s as u16);
                }
            }
        }
        Ok(Self { counts, symbols })
    }
    fn symbol(&self, bits: &mut Bits<'_>) -> Result<usize, Error> {
        let mut code = 0usize;
        let mut first = 0usize;
        let mut offset = 0usize;
        for n in 1..=15 {
            code = (code << 1) | bits.read(1)? as usize;
            let count = usize::from(self.counts[n]);
            if code >= first && code - first < count {
                return Ok(usize::from(self.symbols[offset + code - first]));
            }
            offset += count;
            first = (first + count) << 1;
        }
        Err(Error::BadCode)
    }
}
fn fixed() -> Result<(Tree, Tree), Error> {
    let mut lengths = [8; 288];
    lengths[144..256].fill(9);
    lengths[256..280].fill(7);
    Ok((Tree::new(&lengths, false)?, Tree::new(&[5; 32], false)?))
}
fn dynamic(bits: &mut Bits<'_>) -> Result<(Tree, Tree), Error> {
    let nl = bits.read(5)? as usize + 257;
    let nd = bits.read(5)? as usize + 1;
    let nc = bits.read(4)? as usize + 4;
    if nl > 286 {
        return Err(Error::BadTree);
    }
    const ORDER: [usize; 19] = [
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
    ];
    let mut cl = [0; 19];
    for &at in &ORDER[..nc] {
        cl[at] = bits.read(3)? as u8;
    }
    let tree = Tree::new(&cl, true)?;
    let mut lengths = Vec::with_capacity(nl + nd);
    while lengths.len() < nl + nd {
        let symbol = tree.symbol(bits)?;
        let (value, repeat) = match symbol {
            0..=15 => (symbol as u8, 1),
            16 => (
                *lengths.last().ok_or(Error::BadRepeat)?,
                bits.read(2)? as usize + 3,
            ),
            17 => (0, bits.read(3)? as usize + 3),
            18 => (0, bits.read(7)? as usize + 11),
            _ => return Err(Error::BadCode),
        };
        if repeat > nl + nd - lengths.len() {
            return Err(Error::BadRepeat);
        }
        lengths.resize(lengths.len() + repeat, value);
    }
    if lengths[256] == 0 {
        return Err(Error::MissingEnd);
    }
    Ok((
        Tree::new(&lengths[..nl], false)?,
        Tree::new(&lengths[nl..], false)?,
    ))
}
fn compressed(
    bits: &mut Bits<'_>,
    out: &mut Vec<u8>,
    limit: usize,
    trees: (Tree, Tree),
) -> Result<(), Error> {
    loop {
        match trees.0.symbol(bits)? {
            s @ 0..=255 => {
                if out.len() == limit {
                    return Err(Error::OutputLimit);
                }
                out.push(s as u8);
            }
            256 => return Ok(()),
            s @ 257..=285 => {
                let i = s - 257;
                let len = LENGTH[i] + bits.read(LENGTH_BITS[i])? as usize;
                let d = trees.1.symbol(bits)?;
                if d >= 30 {
                    return Err(Error::BadDistance);
                }
                let distance = DISTANCE[d] + bits.read(DISTANCE_BITS[d])? as usize;
                if distance > out.len() {
                    return Err(Error::BadDistance);
                }
                if len > limit - out.len() {
                    return Err(Error::OutputLimit);
                }
                for _ in 0..len {
                    out.push(out[out.len() - distance]);
                }
            }
            _ => return Err(Error::BadCode),
        }
    }
}
/// Inflate exactly one DEFLATE stream, returning its bytes and byte consumption.
/// The final partially used byte belongs to the stream; its padding is ignored.
pub fn decode(input: &[u8], limit: usize) -> Result<(Vec<u8>, usize), Error> {
    let mut bits = Bits {
        data: input,
        byte: 0,
        bit: 0,
    };
    let mut out = Vec::new();
    loop {
        let last = bits.read(1)? != 0;
        match bits.read(2)? {
            0 => {
                bits.align();
                let len = bits.read(16)? as usize;
                if bits.read(16)? as u16 != !(len as u16) {
                    return Err(Error::StoredLength);
                }
                if len > limit - out.len() {
                    return Err(Error::OutputLimit);
                }
                let end = bits.byte.checked_add(len).ok_or(Error::Truncated)?;
                out.extend_from_slice(input.get(bits.byte..end).ok_or(Error::Truncated)?);
                bits.byte = end;
            }
            1 => compressed(&mut bits, &mut out, limit, fixed()?)?,
            2 => {
                let trees = dynamic(&mut bits)?;
                compressed(&mut bits, &mut out, limit, trees)?;
            }
            _ => return Err(Error::BlockType),
        }
        if last {
            bits.align();
            return Ok((out, bits.byte));
        }
    }
}
