//! TZif files (RFC 8536, versions 1-4), D-016.
//!
//! A zone file is hostile input: every count, index, offset and abbreviation is
//! validated, and a file that fails any check, or carries leap-second records, is not
//! used. Nothing here allocates: the file is read into a fixed buffer and decoded
//! into fixed tables, whose sizes are the limits a file must respect.

use super::posix::PosixTz;
use crate::cstr::until_nul;
use crate::errno::Errno;
use crate::fd;
use crate::global::Global;

/// Transition times kept; real zones have a few hundred.
pub(super) const MAX_TIMES: usize = 2000;
/// Local time types (the RFC 8536 limit).
pub(super) const MAX_TYPES: usize = 256;
/// Bytes of abbreviations.
pub(super) const MAX_CHARS: usize = 512;
/// Largest file read.
const MAX_FILE: usize = 65536;
/// Longest footer TZ string, exclusive.
const MAX_FOOTER: usize = 1024;
/// RFC 8536: utoff SHOULD be in [-89999, 93599].
const UTOFF_MIN: i64 = -89999;
const UTOFF_MAX: i64 = 93599;

const HEADER_SIZE: usize = 44;
const MAGIC: &[u8] = b"TZif";

/// The decoded data block of a zone file.
pub(super) struct Table {
    /// Transition instants, strictly ascending.
    pub times: [i64; MAX_TIMES],
    /// The time type that starts at each transition.
    pub idx: [u8; MAX_TIMES],
    pub timecnt: usize,
    /// Per time type: seconds east of UTC, DST flag, start of the abbreviation in
    /// `chars`.
    pub type_off: [i64; MAX_TYPES],
    pub type_dst: [bool; MAX_TYPES],
    pub type_abbr: [u16; MAX_TYPES],
    pub typecnt: usize,
    /// NUL-terminated abbreviations.
    chars: [u8; MAX_CHARS],
    charcnt: usize,
}

impl Table {
    pub(super) const fn new() -> Table {
        Table {
            times: [0; MAX_TIMES],
            idx: [0; MAX_TIMES],
            timecnt: 0,
            type_off: [0; MAX_TYPES],
            type_dst: [false; MAX_TYPES],
            type_abbr: [0; MAX_TYPES],
            typecnt: 0,
            chars: [0; MAX_CHARS],
            charcnt: 0,
        }
    }

    pub(super) fn clear(&mut self) {
        self.timecnt = 0;
        self.typecnt = 0;
        self.charcnt = 0;
    }

    /// The abbreviation of time type `i`. Loading checked that it starts inside the
    /// character block and ends with a NUL there; the lookups still cannot go out of
    /// range if that were ever untrue.
    pub(super) fn abbr(&self, i: usize) -> &[u8] {
        let start = usize::from(self.type_abbr[i]);
        until_nul(self.chars.get(start..self.charcnt).unwrap_or(&[]))
    }
}

/// The file being parsed. Kept out of the stack (64 KiB) and separate from the
/// tables, so that it lands in zero-initialised memory.
static FILE: Global<[u8; MAX_FILE + 1]> = Global::new([0; MAX_FILE + 1]);

fn be32(p: &[u8]) -> u64 {
    u64::from(u32::from_be_bytes([p[0], p[1], p[2], p[3]]))
}

fn be32s(p: &[u8]) -> i64 {
    i64::from(i32::from_be_bytes([p[0], p[1], p[2], p[3]]))
}

fn be64s(p: &[u8]) -> i64 {
    i64::from_be_bytes([p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]])
}

/// The six counts of a TZif header.
struct Header {
    isutcnt: u64,
    isstdcnt: u64,
    leapcnt: u64,
    timecnt: u64,
    typecnt: u64,
    charcnt: u64,
}

impl Header {
    /// `p` holds at least the 44 header bytes.
    fn read(p: &[u8]) -> Header {
        Header {
            isutcnt: be32(&p[20..24]),
            isstdcnt: be32(&p[24..28]),
            leapcnt: be32(&p[28..32]),
            timecnt: be32(&p[32..36]),
            typecnt: be32(&p[36..40]),
            charcnt: be32(&p[40..44]),
        }
    }

    /// Size of the data block with `tsize`-byte times. Counts are below 2^32, so
    /// this stays far below 2^64.
    fn block_size(&self, tsize: u64) -> u64 {
        self.timecnt * tsize
            + self.timecnt
            + self.typecnt * 6
            + self.charcnt
            + self.leapcnt * (tsize + 4)
            + self.isstdcnt
            + self.isutcnt
    }
}

/// Splits the first `n` bytes off `data`; `None` if it is shorter.
fn take<'a>(data: &mut &'a [u8], n: usize) -> Option<&'a [u8]> {
    if n > data.len() {
        return None;
    }
    let (head, tail) = data.split_at(n);
    *data = tail;
    Some(head)
}

/// Validates and loads one data block (times of `tsize` bytes, 4 or 8) into `table`.
/// On `None` the table's contents are unspecified.
fn load_block(mut data: &[u8], h: &Header, tsize: usize, table: &mut Table) -> Option<()> {
    if h.typecnt == 0
        || h.typecnt > MAX_TYPES as u64
        || h.charcnt == 0
        || h.charcnt > MAX_CHARS as u64
        || h.timecnt > MAX_TIMES as u64
        || (h.isutcnt != 0 && h.isutcnt != h.typecnt)
        || (h.isstdcnt != 0 && h.isstdcnt != h.typecnt)
    {
        return None;
    }
    if h.leapcnt != 0 {
        return None; // leap-second ("right/") zones are not supported
    }
    // All within the table sizes checked above.
    let timecnt = h.timecnt as usize;
    let typecnt = h.typecnt as usize;
    let charcnt = h.charcnt as usize;

    let times = take(&mut data, timecnt * tsize)?;
    for (i, raw) in times.chunks_exact(tsize).enumerate() {
        let t = if tsize == 8 { be64s(raw) } else { be32s(raw) };
        if i > 0 && t <= table.times[i - 1] {
            return None; // must be strictly ascending
        }
        table.times[i] = t;
    }

    let indices = take(&mut data, timecnt)?;
    for (i, &index) in indices.iter().enumerate() {
        if usize::from(index) >= typecnt {
            return None;
        }
        table.idx[i] = index;
    }

    let types = take(&mut data, typecnt * 6)?;
    let chars = take(&mut data, charcnt)?;
    table.chars[..charcnt].copy_from_slice(chars);
    table.charcnt = charcnt;
    // Six bytes per type: utoff (4), isdst, abbreviation index.
    for (i, raw) in types.as_chunks::<6>().0.iter().enumerate() {
        let off = be32s(raw);
        let isdst = raw[4];
        let abbr = usize::from(raw[5]);
        if !(UTOFF_MIN..=UTOFF_MAX).contains(&off) || isdst > 1 || abbr >= charcnt {
            return None;
        }
        // The abbreviation must end with a NUL inside the character block.
        if !chars[abbr..].contains(&0) {
            return None;
        }
        table.type_off[i] = off;
        table.type_dst[i] = isdst == 1;
        table.type_abbr[i] = u16::from(raw[5]);
    }

    // No leap-second records (checked above), so the standard/wall and UT/local
    // indicators follow directly.
    let indicators = take(&mut data, (h.isstdcnt + h.isutcnt) as usize)?;
    if indicators.iter().any(|&b| b > 1) {
        return None;
    }
    table.timecnt = timecnt;
    table.typecnt = typecnt;
    Some(())
}

/// Parses a TZif image into `table`. Returns the footer rule (`Some(None)` when the
/// file has none), or `None` if the file is not valid; the table's contents are then
/// unspecified.
fn parse(image: &[u8], table: &mut Table) -> Option<Option<PosixTz>> {
    if image.len() < HEADER_SIZE || !image.starts_with(MAGIC) {
        return None;
    }
    let version = image[4];
    if version != 0 && !(b'2'..=b'4').contains(&version) {
        return None;
    }
    let h = Header::read(image);
    let need = HEADER_SIZE as u64 + h.block_size(4);
    if need > image.len() as u64 {
        return None;
    }
    let need = need as usize; // at most the image length

    if version == 0 {
        if need != image.len() {
            return None;
        }
        load_block(&image[HEADER_SIZE..], &h, 4, table)?;
        return Some(None);
    }

    // Version 2+: skip the 32-bit block and use the 64-bit one and the footer.
    let image = &image[need..];
    if image.len() < HEADER_SIZE || !image.starts_with(MAGIC) || image[4] != version {
        return None;
    }
    let h = Header::read(image);
    let need = HEADER_SIZE as u64 + h.block_size(8);
    if need > image.len() as u64 {
        return None;
    }
    let need = need as usize;
    load_block(&image[HEADER_SIZE..need], &h, 8, table)?;

    // Footer: "\n" TZ-string "\n", nothing after it.
    let footer = &image[need..];
    if footer.len() < 2 || footer[0] != b'\n' || footer[footer.len() - 1] != b'\n' {
        return None;
    }
    let rule = &footer[1..footer.len() - 1];
    if rule.len() >= MAX_FOOTER || rule.iter().any(|&c| c == b'\n' || c == 0) {
        return None;
    }
    if rule.is_empty() {
        return Some(None);
    }
    PosixTz::parse(rule).map(Some)
}

/// Reads the file at `path` into `buf`; returns its length, or `None` if it cannot be
/// read or does not fit (a file that fills the buffer is larger than `MAX_FILE`).
fn read_file(path: &[u8], buf: &mut [u8]) -> Option<usize> {
    let file = fd::open(path, fd::O_RDONLY | fd::O_CLOEXEC, 0).ok()?;
    let mut len = 0;

    let complete = loop {
        match fd::read(file, &mut buf[len..]) {
            Ok(0) => break true,
            Ok(n) => {
                len += n;
                if len == buf.len() {
                    break false;
                }
            }
            Err(Errno::EINTR) => {}
            Err(_) => break false,
        }
    };
    // Nothing was written, so a failed close loses nothing.
    let _ = fd::close(file);
    complete.then_some(len)
}

/// Reads and parses the zone file at `path` into `table`. Returns its footer rule, or
/// `None` if the file cannot be used (the table's contents are then unspecified).
pub(super) fn load(path: &[u8], table: &mut Table) -> Option<Option<PosixTz>> {
    FILE.with(|buf| {
        let len = read_file(path, &mut buf[..])?;
        parse(&buf[..len], table)
    })
}
