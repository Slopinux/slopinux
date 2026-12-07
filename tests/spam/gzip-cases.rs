//! Hand-made gzip cases plus an independent zlib-generated dynamic-tree vector.
use super::Checks;
use alloc::vec;
use alloc::vec::Vec;
use spam::gzip::{self, Error};

fn member(body: &[u8], plain: &[u8]) -> Vec<u8> {
    let mut v = vec![31, 139, 8, 0, 0, 0, 0, 0, 0, 255];
    v.extend_from_slice(body);
    v.extend_from_slice(&gzip::crc32(plain).to_le_bytes());
    v.extend_from_slice(&(plain.len() as u32).to_le_bytes());
    v
}
fn unhex(s: &str) -> Vec<u8> {
    s.as_bytes()
        .as_chunks::<2>()
        .0
        .iter()
        .map(|p| {
            let digit = |b: u8| if b <= b'9' { b - b'0' } else { b - b'a' + 10 };
            digit(p[0]) * 16 + digit(p[1])
        })
        .collect()
}
pub(super) fn run(c: &mut Checks) {
    c.check(
        gzip::crc32(b"123456789") == 0xcbf43926,
        "gzip: IEEE CRC32 check value",
    );
    for input in [&b""[..], b"hello", b"aaaaaaaaaaaaaaaaaaa", b"\0\xff\x80\0"] {
        let encoded = gzip::encode(input);
        c.check(
            gzip::decode(&encoded, input.len()).as_deref() == Ok(input),
            "gzip: round trip",
        );
        c.check(
            gzip::encode(input) == encoded,
            "gzip: deterministic encoding",
        );
        for n in 0..encoded.len() {
            c.check(
                gzip::decode(&encoded[..n], 100).is_err(),
                "gzip: every truncated prefix refused",
            );
        }
        if !input.is_empty() {
            c.check(
                gzip::decode(&encoded, input.len() - 1) == Err(Error::OutputLimit),
                "gzip: exact output cap",
            );
        }
    }
    let plain = vec![b'x'; 200_000];
    let packed = gzip::encode(&plain);
    c.check(
        packed.len() < plain.len() / 10,
        "gzip: LZ77 really compresses",
    );
    c.check(
        gzip::decode(&packed, plain.len()) == Ok(plain),
        "gzip: overlapping copies and long output",
    );
    c.check(
        gzip::decode(&packed, 1024) == Err(Error::OutputLimit),
        "gzip: decompression bomb bounded",
    );
    // Independently constructed RFC 1951 bit streams for malformed trees/codes.
    c.check(
        gzip::decode(&member(&[5, 0, 0, 0], b""), 100) == Err(Error::BadTree),
        "gzip: malformed DEFLATE BadTree",
    );
    c.check(
        gzip::decode(&member(&[5, 0, 146, 0], b""), 100) == Err(Error::BadTree),
        "gzip: malformed DEFLATE BadTree",
    );
    c.check(
        gzip::decode(&member(&[5, 0, 4, 0], b""), 100) == Err(Error::BadTree),
        "gzip: malformed DEFLATE BadTree",
    );
    c.check(
        gzip::decode(&member(&[5, 0, 2, 36], b""), 100) == Err(Error::BadRepeat),
        "gzip: malformed DEFLATE BadRepeat",
    );
    c.check(
        gzip::decode(&member(&[5, 0, 128, 228, 127, 27], b""), 100) == Err(Error::MissingEnd),
        "gzip: malformed DEFLATE MissingEnd",
    );
    c.check(
        gzip::decode(&member(&[5, 0, 128, 228, 255, 31], b""), 100) == Err(Error::BadRepeat),
        "gzip: malformed DEFLATE BadRepeat",
    );
    c.check(
        gzip::decode(&member(&[27, 3], b""), 100) == Err(Error::BadCode),
        "gzip: malformed DEFLATE BadCode",
    );
    c.check(
        gzip::decode(&member(&[75, 4, 62], b""), 100) == Err(Error::BadDistance),
        "gzip: malformed DEFLATE BadDistance",
    );
    let stored = member(&[1, 3, 0, 252, 255, b'a', b'b', b'c'], b"abc");
    c.check(
        gzip::decode(&stored, 3).as_deref() == Ok(&b"abc"[..]),
        "gzip: stored block",
    );
    let mut bad = stored.clone();
    bad[13] ^= 1;
    c.check(
        gzip::decode(&bad, 3) == Err(Error::StoredLength),
        "gzip: LEN/NLEN mismatch",
    );
    c.check(
        gzip::decode(&member(&[7], b""), 0) == Err(Error::BlockType),
        "gzip: reserved block type",
    );
    // Fixed codes: length 3, distance 1 before any literal.
    c.check(
        gzip::decode(&member(&[3, 2, 0], b""), 100) == Err(Error::BadDistance),
        "gzip: backwards reference before start",
    );
    for (offset, error) in [
        (0, Error::Header),
        (2, Error::Header),
        (3, Error::Header),
        (stored.len() - 8, Error::DataCrc),
        (stored.len() - 4, Error::Size),
    ] {
        let mut bad = stored.clone();
        bad[offset] ^= if offset == 3 { 32 } else { 1 };
        c.check(
            gzip::decode(&bad, 100) == Err(error),
            "gzip: header, checksum and size refusals",
        );
    }
    let mut both = stored.clone();
    both.extend_from_slice(&stored);
    c.check(
        gzip::decode(&both, 6).as_deref() == Ok(&b"abcabc"[..]),
        "gzip: concatenated members",
    );
    c.check(
        gzip::decode(&both, 5) == Err(Error::OutputLimit),
        "gzip: cap shared across members",
    );
    let mut tail = stored.clone();
    tail.extend_from_slice(b"not a gzip member");
    c.check(
        gzip::decode(&tail, 100) == Err(Error::TrailingData),
        "gzip: trailing garbage",
    );
    // FEXTRA, FNAME, FCOMMENT, FHCRC; none is interpreted as a filesystem path.
    let mut optional = stored[..10].to_vec();
    optional[3] = 30;
    optional.extend_from_slice(&[3, 0, 1, 2, 3]);
    optional.extend_from_slice(b"../../evil\0comment\0");
    let crc = gzip::crc32(&optional) as u16;
    optional.extend_from_slice(&crc.to_le_bytes());
    optional.extend_from_slice(&stored[10..]);
    c.check(
        gzip::decode(&optional, 3).as_deref() == Ok(&b"abc"[..]),
        "gzip: optional fields and header CRC",
    );
    let at = optional.len() - stored.len() + 8;
    optional[at] ^= 1;
    c.check(
        gzip::decode(&optional, 3) == Err(Error::HeaderCrc),
        "gzip: wrong header CRC",
    );
    // Generated with Python zlib.compressobj(6, zlib.DEFLATED, 31), zlib 1.4;
    // data only, no source imported. BTYPE=10 exercises dynamic Huffman decoding.
    let dynamic = unhex("1f8b0800000000000003edcacb1182301400c0bb55bc0aac260da00654d048003f540f6d38b3e7dd74cd312eb7731fa75a3ecf68cb37eecbe3354579e71af3ce43b3fee252bae321c9b22ccbb22ccbb22ccbb22ccbb22ccbb22ccbb22ccbb22ccbf27fe60d04c6591828230000");
    let expected = b"The quick brown fox jumps over the lazy dog.\n".repeat(200);
    c.check(
        gzip::decode(&dynamic, expected.len()) == Ok(expected),
        "gzip: independent dynamic Huffman vector",
    );
}
