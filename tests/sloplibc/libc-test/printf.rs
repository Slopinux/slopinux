//! Tests for `sloplibc::printf` formatting, through `snprintf`, `sprintf`, `fprintf`
//! and a caller-defined sink. The floating-point conversions are in float.rs.
//!
//! Expected strings follow C17 7.21.6.1. Each `check!` names its own arguments, so a
//! failure message shows which case broke.

use alloc::vec::Vec;

use sloplibc::arch::syscall6;
use sloplibc::errno::{syscall_failed, Errno};
use sloplibc::io::Stream;
use sloplibc::printf::{self, snprintf, sprintf, Arg, Sink};
use sloplibc::{fs, Result};

use crate::harness::expect;

fn check_fmt(want: &[u8], fmt: &[u8], args: &[Arg<'_>], what: &str) {
    let mut buf = [0u8; 256];
    let ret = snprintf(&mut buf, fmt, args);
    expect(ret == Ok(want.len()) && &buf[..want.len()] == want, what);
}

macro_rules! check {
    ($want:expr, $fmt:expr $(, $arg:expr)* $(,)?) => {
        check_fmt(
            $want,
            $fmt,
            &[$(Arg::from($arg)),*],
            concat!("snprintf ", stringify!($fmt $(, $arg)*)),
        )
    };
}

fn test_integers() {
    check!(b"0", b"%d", 0);
    check!(b"42", b"%d", 42);
    check!(b"-42", b"%d", -42);
    check!(b"7", b"%i", 7);
    check!(b"2147483647", b"%d", 2147483647);
    check!(b"-2147483648", b"%d", i32::MIN);
    check!(b"4294967295", b"%u", 4294967295u32);
    check!(b"ff", b"%x", 255u32);
    check!(b"FF", b"%X", 255u32);
    check!(b"10", b"%o", 8u32);
    check!(b"-9223372036854775808", b"%ld", i64::MIN);
    check!(b"9223372036854775807", b"%lld", i64::MAX);
    check!(b"18446744073709551615", b"%lu", u64::MAX);
    check!(b"ffffffffffffffff", b"%llx", u64::MAX);
    check!(b"1777777777777777777777", b"%lo", u64::MAX);
    check!(b"DEADBEEF", b"%lX", 0xdeadbeefu64);

    // Length modifiers convert the argument to the narrow type.
    check!(b"44", b"%hhd", 300);
    check!(b"-1", b"%hhd", 255);
    check!(b"255", b"%hhu", -1);
    check!(b"4464", b"%hd", 70000);
    check!(b"65535", b"%hu", -1);
    check!(b"123", b"%zu", 123usize);
    check!(b"-5", b"%td", -5isize);
    check!(b"-7", b"%jd", -7i64);
    check!(b"ffffffffffffffff", b"%jx", u64::MAX);

    // Without a length modifier the value is converted to a 32-bit int or unsigned,
    // whatever the width of the argument.
    check!(b"1", b"%d", 0x1_0000_0001i64);
    check!(b"-1", b"%d", u64::MAX);
    check!(b"4294967295", b"%u", -1);
    check!(b"4294967295", b"%u", -1i64);
    check!(b"-1", b"%ld", u64::MAX);
    check!(b"18446744073709551615", b"%lu", -1);

    // A byte is an integer argument too, and an integer is a %c argument.
    check!(b"65", b"%d", b'A');
    check!(b"41", b"%x", Arg::Char(b'A'));
    check!(b"A", b"%c", 65);
    check!(b"A", b"%c", 0x141u32);
}

fn test_flags_width_precision() {
    check!(b"   42", b"%5d", 42);
    check!(b"42   |", b"%-5d|", 42);
    check!(b"00042", b"%05d", 42);
    check!(b"-0042", b"%05d", -42);
    check!(b"+5", b"%+d", 5);
    check!(b"-5", b"%+d", -5);
    check!(b" 5", b"% d", 5);
    check!(b"+5", b"%+ d", 5);
    check!(b"42   ", b"%-05d", 42);
    check!(b"5", b"%+u", 5u32);
    check!(b"42", b"%1d", 42);
    check!(b"   42", b"%*d", 5, 42);
    check!(b"42   |", b"%-*d|", 5, 42);
    check!(b"42   |", b"%*d|", -5, 42);

    check!(b"007", b"%.3d", 7);
    check!(b"-007", b"%.3d", -7);
    check!(b"", b"%.0d", 0);
    check!(b"     ", b"%5.0d", 0);
    check!(b"     007", b"%08.3d", 7);
    check!(b"007", b"%.*d", 3, 7);
    check!(b"0", b"%.*d", -1, 0);
    check!(b"", b"%.d", 0);
    check!(b"5", b"%.d", 5);

    check!(b"0xff", b"%#x", 255u32);
    check!(b"0XFF", b"%#X", 255u32);
    check!(b"0", b"%#x", 0u32);
    check!(b"010", b"%#o", 8u32);
    check!(b"0", b"%#o", 0u32);
    check!(b"0", b"%#.0o", 0u32);
    check!(b"010", b"%#.3o", 8u32);
    check!(b"0x0000ff", b"%#08x", 255u32);
    check!(b"  0x00ff", b"%#8.4x", 255u32);

    // '*' takes any integer argument.
    check!(b"   42", b"%*d", 5u64, 42);
    check!(b"42   |", b"%*d|", -5i64, 42);
    check!(b"007", b"%.*d", b'\x03', 7);
}

fn test_chars_strings_pointers() {
    let exact: [u8; 2] = *b"xy";

    check!(b"A", b"%c", b'A');
    check!(b"  A", b"%3c", b'A');
    check!(b"A  |", b"%-3c|", b'A');
    check!(b"abc", b"%s", b"abc");
    check!(b"  abc", b"%5s", b"abc");
    check!(b"abc  |", b"%-5s|", b"abc");
    check!(b"ab", b"%.2s", b"abc");
    check!(b"", b"%.0s", b"abc");
    check!(b"  ab", b"%4.2s", b"abc");
    check!(b"xy", b"%.2s", &exact);
    check!(b"xy", b"%.5s", &exact[..]);
    check!(b"0x1234", b"%p", Arg::Ptr(0x1234));
    check!(b"0x0", b"%p", core::ptr::null::<u8>());
    check!(b"    0x1234", b"%10p", Arg::Ptr(0x1234));
    check!(b"0x1234    |", b"%-10p|", Arg::Ptr(0x1234));
    check!(b"100%", b"100%%");
    check!(b"k=5; v=abc", b"k=%d; v=%s", 5, "abc");
    check!(b"", b"%s", b"");
    check!(b"plain text", b"plain text");

    // A NUL is a byte like any other: as %c, inside a %s argument and in the format.
    check!(b"a\0b", b"a%cb", 0);
    check!(b"[a\0b]", b"[%s]", b"a\0b");
    check!(b"a\0b=1", b"a\0b=%d", 1);
}

// mmap(2), mprotect(2) and munmap(2) on x86_64. sloplibc has no wrappers for them.
const TEST_SYS_MMAP: usize = 9;
const TEST_SYS_MPROTECT: usize = 10;
const TEST_SYS_MUNMAP: usize = 11;
const TEST_PAGE: usize = 4096; // x86_64 base page; mprotect fails loudly if it differs

/// "%.Ns" must not read past the argument. The two bytes are placed at the very end
/// of a mapping whose next page is PROT_NONE, so any over-read faults and the test
/// crashes.
fn test_precision_guard_page() {
    // SAFETY: an anonymous private mapping at an address the kernel chooses touches
    // no existing memory.
    let addr = unsafe {
        syscall6(
            TEST_SYS_MMAP,
            0,
            2 * TEST_PAGE,
            3,    // PROT_READ | PROT_WRITE
            0x22, // MAP_PRIVATE | MAP_ANONYMOUS
            usize::MAX,
            0,
        )
    };
    expect(!syscall_failed(addr), "mmap two pages for the guard-page test");
    if syscall_failed(addr) {
        return;
    }
    let addr = addr as usize;
    // SAFETY: the second page of the mapping made above; nothing refers to it.
    let ret = unsafe { syscall6(TEST_SYS_MPROTECT, addr + TEST_PAGE, TEST_PAGE, 0, 0, 0, 0) };
    expect(ret == 0, "mprotect the guard page");
    {
        // SAFETY: the first page is mapped readable and writable, is zero-filled,
        // and this is the only reference to it; it ends before the page is unmapped.
        let page = unsafe { core::slice::from_raw_parts_mut(addr as *mut u8, TEST_PAGE) };
        page[TEST_PAGE - 2] = b'x';
        page[TEST_PAGE - 1] = b'y';
        let end: &[u8] = page;
        check!(b"xy", b"%.2s", &end[TEST_PAGE - 2..]);
        check!(b"y", b"%.1s", &end[TEST_PAGE - 1..]);
        check!(b"  xy", b"%4.2s", &end[TEST_PAGE - 2..]);
        check!(b"xy", b"%s", &end[TEST_PAGE - 2..]);
        check!(b"x", b"%.1s", &end[TEST_PAGE - 2..]);
    }
    // SAFETY: unmaps exactly the mapping made above, which nothing refers to now.
    let ret = unsafe { syscall6(TEST_SYS_MUNMAP, addr, 2 * TEST_PAGE, 0, 0, 0, 0) };
    expect(ret == 0, "munmap the pages");
}

fn test_truncation() {
    let mut small = [b'z'; 4];
    expect(snprintf(&mut small, b"abcdef", &[]) == Ok(6), "snprintf returns the full length");
    expect(&small == b"abcd", "snprintf truncates to the buffer");

    small = [b'z'; 4];
    expect(
        snprintf(&mut small[..1], b"abcdef", &[]) == Ok(6) && &small == b"azzz",
        "snprintf with size 1 writes one byte",
    );
    small = [b'z'; 4];
    expect(
        snprintf(&mut small[..0], b"abcdef", &[]) == Ok(6) && &small == b"zzzz",
        "snprintf with size 0 writes nothing",
    );
    expect(
        snprintf(&mut [], b"%d-%s", &[1234.into(), "xy".into()]) == Ok(7),
        "snprintf into an empty buffer measures",
    );
    small = [b'z'; 4];
    expect(
        snprintf(&mut small, b"ab", &[]) == Ok(2) && &small == b"abzz",
        "snprintf writes nothing past the result",
    );

    small = [b'z'; 4];
    expect(
        snprintf(&mut small, b"%10d", &[5.into()]) == Ok(10) && &small == b"    ",
        "snprintf truncates padding",
    );
    small = [b'z'; 4];
    expect(
        snprintf(&mut small, b"%-10d", &[5.into()]) == Ok(10) && &small == b"5   ",
        "snprintf truncates trailing padding",
    );
    small = [b'z'; 4];
    expect(
        snprintf(&mut small, b"%06d|", &[(-5).into()]) == Ok(7) && &small == b"-000",
        "snprintf truncates zero padding",
    );

    // A huge width is counted, not written: MAX_LEN itself is still representable.
    expect(
        snprintf(&mut [], b"%2147483647d", &[1.into()]) == Ok(printf::MAX_LEN),
        "snprintf of width INT_MAX returns INT_MAX",
    );
    expect(
        snprintf(&mut small, b"%*d", &[(-2147483647).into(), 1.into()]) == Ok(printf::MAX_LEN)
            && &small == b"1   ",
        "a '*' width of -INT_MAX left-justifies in INT_MAX columns",
    );
}

fn test_sprintf() {
    let mut out = Vec::new();
    expect(
        sprintf(&mut out, b"%s-%04d", &["id".into(), 7.into()]) == Ok(7) && out == b"id-0007",
        "sprintf formats into a vector",
    );
    expect(
        sprintf(&mut out, b"|%5.1f|", &[2.25.into()]) == Ok(7) && out == b"id-0007|  2.2|",
        "sprintf appends to what the vector holds",
    );
    expect(
        sprintf(&mut out, b"%d %n", &[1.into()]) == Err(Errno::EINVAL) && out == b"id-0007|  2.2|",
        "a rejected format leaves the vector unchanged",
    );
    expect(
        sprintf(&mut out, b"abc%d%*d", &[1.into(), i32::MIN.into(), 1.into()])
            == Err(Errno::EOVERFLOW)
            && out == b"id-0007|  2.2|",
        "an error in the middle takes back what sprintf appended",
    );
    out.clear();
    expect(
        sprintf(&mut out, b"%-300s|", &["x".into()]) == Ok(301)
            && out.len() == 301
            && out[0] == b'x'
            && out[1..300].iter().all(|&b| b == b' ')
            && out[300] == b'|',
        "sprintf grows the vector for padding",
    );
}

/// A sink that keeps everything and can be told to fail.
struct Recorder {
    data: Vec<u8>,
    /// Fail once this many bytes have been taken.
    limit: usize,
    writes: usize,
    fills: usize,
}

impl Recorder {
    fn new(limit: usize) -> Recorder {
        Recorder { data: Vec::new(), limit, writes: 0, fills: 0 }
    }

    fn admit(&self, more: usize) -> Result<()> {
        if self.data.len() + more > self.limit {
            return Err(Errno::EIO);
        }
        Ok(())
    }
}

impl Sink for Recorder {
    fn write(&mut self, bytes: &[u8]) -> Result<()> {
        self.admit(bytes.len())?;
        self.writes += 1;
        self.data.extend_from_slice(bytes);
        Ok(())
    }

    fn fill(&mut self, byte: u8, count: usize) -> Result<()> {
        self.admit(count)?;
        self.fills += 1;
        self.data.resize(self.data.len() + count, byte);
        Ok(())
    }
}

fn test_sink() {
    let mut sink = Recorder::new(usize::MAX);
    // The '*' arguments stand in for what C passes through a va_list.
    let args = [Arg::Str(b"v"), Arg::Int(-3), Arg::Uint(26)];
    expect(
        printf::format(&mut sink, b"%s:%d:%x", &args) == Ok(7) && sink.data == b"v:-3:1a",
        "format takes an argument slice and a caller's sink",
    );

    let mut sink = Recorder::new(usize::MAX);
    expect(
        printf::format(&mut sink, b"[%6.3d]", &[7.into()]) == Ok(8)
            && sink.data == b"[   007]"
            && sink.fills == 2,
        "padding reaches the sink as fills",
    );

    let mut sink = Recorder::new(usize::MAX);
    expect(
        printf::format(&mut sink, b"", &[]) == Ok(0) && sink.writes == 0 && sink.fills == 0,
        "an empty format produces nothing",
    );

    let mut sink = Recorder::new(5);
    expect(
        printf::format(&mut sink, b"abc%4d|%s", &[1.into(), "never".into()]) == Err(Errno::EIO)
            && sink.data == b"abc",
        "a sink error ends the formatting and is returned",
    );
}

fn test_streams() {
    let mut buf = [0u8; 64];

    match Stream::open(b"slop-printf-stream", b"w") {
        Err(_) => expect(false, "open a stream for the fprintf test"),
        Ok(mut f) => {
            expect(
                printf::fprintf(&mut f, b"n=%d %s\n", &[42.into(), "x".into()]) == Ok(7),
                "fprintf returns the byte count",
            );
            expect(
                printf::fprintf(&mut f, b"%-40s|%05.1f", &["pad".into(), 2.5.into()]) == Ok(46),
                "fprintf pads on a stream",
            );
            expect(
                printf::fprintf(&mut f, b"%d %q", &[1.into(), 2.into()]) == Err(Errno::EINVAL),
                "fprintf of a bad format fails with EINVAL",
            );
            expect(!f.error(), "a rejected format does not touch the stream");
            expect(f.close().is_ok(), "close the fprintf stream");
        }
    }
    match Stream::open(b"slop-printf-stream", b"r") {
        Err(_) => expect(false, "reopen the fprintf stream"),
        Ok(mut f) => {
            let n = f.read(&mut buf);
            let mut want = Vec::new();
            want.extend_from_slice(b"n=42 x\npad");
            want.resize(want.len() + 37, b' ');
            want.extend_from_slice(b"|002.5");
            expect(buf[..n] == want[..], "the stream holds what fprintf wrote");

            expect(
                printf::fprintf(&mut f, b"%d", &[1.into()]) == Err(Errno::EBADF),
                "fprintf on a read-only stream fails with EBADF",
            );
            expect(f.error(), "the failed fprintf sets the stream's error indicator");
            expect(f.close().is_ok(), "close the read-only stream");
        }
    }
    expect(fs::unlink(b"slop-printf-stream").is_ok(), "unlink the fprintf stream file");

    // Nothing may reach standard output here: the test script compares it.
    expect(printf::printf(b"%s%.0d", &["".into(), 0.into()]) == Ok(0), "printf of nothing returns 0");
}

/// A rejected call must fail with `err` and leave the buffer alone.
fn expect_rejected(fmt: &[u8], args: &[Arg<'_>], err: Errno, what: &str) {
    let mut buf = [b'z'; 16];
    expect(snprintf(&mut buf, fmt, args) == Err(err), what);
    expect(buf == [b'z'; 16], what);
}

fn expect_invalid(fmt: &[u8], err: Errno, what: &str) {
    expect_rejected(fmt, &[Arg::Int(1), Arg::Int(2)], err, what);
}

fn test_errors() {
    const UNSUPPORTED: [&[u8]; 23] = [
        b"%n", b"%Lf", b"%Le", b"%hf", b"%hhg", b"%llf", b"%ja", b"%zf", b"%tE", b"%lc", b"%ls",
        b"%hp", b"%hs", b"%q", b"%", b"abc%", b"%5%", b"%-%", b"%llld", b"%hhhd", b"%ll",
        // The end of the slice or a NUL where the conversion should be.
        b"%5.2", b"%\0",
    ];

    for fmt in UNSUPPORTED {
        expect_invalid(
            fmt,
            Errno::EINVAL,
            "an unsupported or malformed format fails with EINVAL, writes nothing",
        );
    }
    expect_invalid(
        b"ok %d then %n",
        Errno::EINVAL,
        "a bad conversion after a good one still writes nothing",
    );

    expect_invalid(b"%2147483648d", Errno::EOVERFLOW, "a width above INT_MAX fails with EOVERFLOW");
    expect_invalid(
        b"%.2147483648d",
        Errno::EOVERFLOW,
        "a precision above INT_MAX fails with EOVERFLOW",
    );
    // Values that wrap a 32-bit int back to a small positive number, and ones that
    // wrap 64 bits.
    expect_invalid(b"%4294967297d", Errno::EOVERFLOW, "a width of 2^32+1 fails with EOVERFLOW");
    expect_invalid(
        b"%.4294967297d",
        Errno::EOVERFLOW,
        "a precision of 2^32+1 fails with EOVERFLOW",
    );
    expect_invalid(
        b"%18446744073709551617d",
        Errno::EOVERFLOW,
        "a width of 2^64+1 fails with EOVERFLOW",
    );
    expect_invalid(
        b"%.99999999999999999999999999999999d",
        Errno::EOVERFLOW,
        "a precision of 32 digits fails with EOVERFLOW",
    );
    // A malformed format is reported even when the arguments do not match either.
    expect_rejected(
        b"%s %2147483648d",
        &[],
        Errno::EOVERFLOW,
        "a format error takes precedence over missing arguments",
    );

    expect(
        snprintf(&mut [], b"%2147483647d%d", &[1.into(), 2.into()]) == Err(Errno::EOVERFLOW),
        "a result longer than INT_MAX fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut [], b"%2147483646d%s", &[1.into(), "ab".into()]) == Err(Errno::EOVERFLOW),
        "a string that passes INT_MAX fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut [], b"%2147483646d%%", &[1.into()]) == Ok(printf::MAX_LEN)
            && snprintf(&mut [], b"%2147483647d%%", &[1.into()]) == Err(Errno::EOVERFLOW)
            && snprintf(&mut [], b"%2147483647dx", &[1.into()]) == Err(Errno::EOVERFLOW),
        "a literal byte that passes INT_MAX fails with EOVERFLOW",
    );
    let mut buf = [0u8; 16];
    expect(
        snprintf(&mut buf, b"%*d", &[i32::MIN.into(), 1.into()]) == Err(Errno::EOVERFLOW),
        "a '*' width of INT_MIN fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut buf, b"%*d", &[2147483648i64.into(), 1.into()]) == Err(Errno::EOVERFLOW)
            && snprintf(&mut buf, b"%*d", &[u64::MAX.into(), 1.into()]) == Err(Errno::EOVERFLOW)
            && snprintf(&mut buf, b"%*d", &[i64::MIN.into(), 1.into()]) == Err(Errno::EOVERFLOW),
        "a '*' width outside the int range fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut buf, b"%.*d", &[2147483648i64.into(), 1.into()]) == Err(Errno::EOVERFLOW)
            && snprintf(&mut buf, b"%.*d", &[u64::MAX.into(), 1.into()]) == Err(Errno::EOVERFLOW),
        "a '*' precision above INT_MAX fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut buf, b"%.*d", &[i64::MIN.into(), 1.into()]) == Ok(1) && buf[0] == b'1',
        "any negative '*' precision means none",
    );
}

/// A conversion without an argument of its kind is an error value, found before
/// anything is produced.
fn test_argument_mismatch() {
    let what = "a missing argument fails with EINVAL, writes nothing";
    expect_rejected(b"%d", &[], Errno::EINVAL, what);
    expect_rejected(b"%d %d", &[1.into()], Errno::EINVAL, what);
    expect_rejected(b"text %s", &[], Errno::EINVAL, what);
    expect_rejected(b"%*d", &[5.into()], Errno::EINVAL, what);
    expect_rejected(b"%.*d", &[5.into()], Errno::EINVAL, what);
    expect_rejected(b"%*.*f", &[5.into(), 2.into()], Errno::EINVAL, what);
    expect_rejected(b"%c%c%c", &[b'a'.into(), b'b'.into()], Errno::EINVAL, what);

    let what = "an argument of the wrong kind fails with EINVAL, writes nothing";
    expect_rejected(b"%d", &["1".into()], Errno::EINVAL, what);
    expect_rejected(b"%u", &[1.0.into()], Errno::EINVAL, what);
    expect_rejected(b"%x", &[Arg::Ptr(1)], Errno::EINVAL, what);
    expect_rejected(b"%c", &["a".into()], Errno::EINVAL, what);
    expect_rejected(b"%c", &[1.0.into()], Errno::EINVAL, what);
    expect_rejected(b"%s", &[1.into()], Errno::EINVAL, what);
    expect_rejected(b"%s", &[b'a'.into()], Errno::EINVAL, what);
    expect_rejected(b"%s", &[Arg::Ptr(0)], Errno::EINVAL, what);
    expect_rejected(b"%p", &[1.into()], Errno::EINVAL, what);
    expect_rejected(b"%p", &["a".into()], Errno::EINVAL, what);
    expect_rejected(b"%f", &[1.into()], Errno::EINVAL, what);
    expect_rejected(b"%g", &["1.5".into()], Errno::EINVAL, what);
    expect_rejected(b"%a", &[Arg::Ptr(1)], Errno::EINVAL, what);
    expect_rejected(b"%*d", &["5".into(), 1.into()], Errno::EINVAL, what);
    expect_rejected(b"%.*d", &[5.0.into(), 1.into()], Errno::EINVAL, what);
    expect_rejected(b"%*s", &["a".into(), 5.into()], Errno::EINVAL, what);
    expect_rejected(b"ok %d then %s", &[1.into(), 2.into()], Errno::EINVAL, what);

    // "%%" takes no argument, and arguments the format does not use are ignored.
    check!(b"%1", b"%%%d", 1);
    check!(b"1", b"%d", 1, 2, "three");
    check!(b"plain", b"plain", 1);
}

pub fn run() {
    test_integers();
    test_flags_width_precision();
    test_chars_strings_pointers();
    test_truncation();
    test_precision_guard_page();
    test_sprintf();
    test_sink();
    test_streams();
    test_errors();
    test_argument_mismatch();
}
