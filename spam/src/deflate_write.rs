//! Deterministic RFC 1951 encoder: fixed Huffman plus bounded LZ77 matching.
//! One candidate per three-byte hash bounds work even for adversarial input.
//! Stored blocks are used when they would be smaller than the fixed-code stream.
use crate::deflate::{DISTANCE, DISTANCE_BITS, LENGTH, LENGTH_BITS};
use alloc::vec;
use alloc::vec::Vec;

struct Bits {
    bytes: Vec<u8>,
    bit: u8,
}
impl Bits {
    fn write(&mut self, value: u32, n: u8) {
        for i in 0..n {
            if self.bit == 0 {
                self.bytes.push(0);
            }
            let at = self.bytes.len() - 1;
            self.bytes[at] |= (((value >> i) & 1) as u8) << self.bit;
            self.bit = (self.bit + 1) % 8;
        }
    }
    fn code(&mut self, value: u32, n: u8) {
        self.write(value.reverse_bits() >> (32 - n), n);
    }
    fn literal(&mut self, s: usize) {
        let (v, n) = match s {
            0..=143 => (s + 0x30, 8),
            144..=255 => (s - 144 + 0x190, 9),
            256..=279 => (s - 256, 7),
            _ => (s - 280 + 0xc0, 8),
        };
        self.code(v as u32, n);
    }
}
fn hash(input: &[u8], at: usize) -> usize {
    (usize::from(input[at]) * 251 + usize::from(input[at + 1]) * 31 + usize::from(input[at + 2]))
        & 65535
}
fn stored(input: &[u8]) -> Vec<u8> {
    let mut out = Vec::new();
    if input.is_empty() {
        out.extend_from_slice(&[1, 0, 0, 255, 255]);
    }
    for (i, chunk) in input.chunks(65535).enumerate() {
        out.push(u8::from((i + 1) * 65535 >= input.len()));
        let n = chunk.len() as u16;
        out.extend_from_slice(&n.to_le_bytes());
        out.extend_from_slice(&(!n).to_le_bytes());
        out.extend_from_slice(chunk);
    }
    out
}
pub fn encode(input: &[u8]) -> Vec<u8> {
    let mut bits = Bits {
        bytes: Vec::new(),
        bit: 0,
    };
    bits.write(3, 3); // BFINAL=1, BTYPE=01
    let mut latest = vec![usize::MAX; 65536];
    let mut at = 0;
    while at < input.len() {
        let mut len = 0;
        let mut distance = 0;
        if input.len() - at >= 3 {
            let key = hash(input, at);
            let prev = latest[key];
            if prev != usize::MAX && at - prev <= 32768 {
                let max = (input.len() - at).min(258);
                while len < max && input[prev + len] == input[at + len] {
                    len += 1;
                }
                distance = at - prev;
            }
        }
        let consumed = if len >= 3 {
            let l = (0..LENGTH.len())
                .rev()
                .find(|&i| LENGTH[i] <= len)
                .unwrap_or(0);
            bits.literal(l + 257);
            bits.write((len - LENGTH[l]) as u32, LENGTH_BITS[l]);
            let d = (0..DISTANCE.len())
                .rev()
                .find(|&i| DISTANCE[i] <= distance)
                .unwrap_or(0);
            bits.code(d as u32, 5);
            bits.write((distance - DISTANCE[d]) as u32, DISTANCE_BITS[d]);
            len
        } else {
            bits.literal(usize::from(input[at]));
            1
        };
        for p in at..at + consumed {
            if input.len() - p >= 3 {
                latest[hash(input, p)] = p;
            }
        }
        at += consumed;
    }
    bits.literal(256);
    let blocks = input.len() / 65535 + usize::from(!input.len().is_multiple_of(65535));
    let stored_size = input.len().saturating_add(blocks.max(1).saturating_mul(5));
    if stored_size < bits.bytes.len() {
        stored(input)
    } else {
        bits.bytes
    }
}
