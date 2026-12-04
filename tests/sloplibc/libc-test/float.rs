//! Tests for the floating-point conversions of `sloplibc::printf` (D-015): the
//! generated table in printf_float_cases.rs, plus cases a table cannot express ('*'
//! width and precision, streams, results near INT_MAX).

#[path = "printf_float_cases.rs"]
mod cases;

use alloc::format;

use sloplibc::bytes::Lossy;
use sloplibc::errno::Errno;
use sloplibc::io::Stream;
use sloplibc::printf::{self, snprintf, Arg};
use sloplibc::fs;

use crate::harness::expect;

fn test_table() {
    let mut out = [0u8; 4096];
    let mut bad = 0usize;

    for &(fmt, bits, want) in cases::FLOAT_CASES.iter() {
        let ret = snprintf(&mut out, fmt, &[Arg::Float(f64::from_bits(bits))]);
        if ret != Ok(want.len()) || &out[..want.len()] != want {
            // Name the first few failures; the count covers the rest.
            if bad < 10 {
                let got = match ret {
                    Ok(n) => &out[..n.min(60)],
                    Err(_) => b"(error)".as_slice(),
                };
                let what = format!(
                    "float case {} of {:016x}: want [{}] got [{}]",
                    Lossy(fmt),
                    bits,
                    Lossy(&want[..want.len().min(60)]),
                    Lossy(got),
                );
                expect(false, &what);
            }
            bad += 1;
        }
    }
    expect(cases::FLOAT_CASES.len() == 10561, "the float table has all 10561 cases");
    expect(bad == 0, "every generated float case matches");
}

fn check(want: &[u8], fmt: &[u8], args: &[Arg<'_>], what: &str) {
    let mut out = [0u8; 64];
    expect(snprintf(&mut out, fmt, args) == Ok(want.len()) && &out[..want.len()] == want, what);
}

fn test_by_hand() {
    // A value that rounds at the third place, not a stand-in for pi.
    #[allow(clippy::approx_constant)]
    let rounds_up = 3.14159;
    check(
        b"     3.142|",
        b"%*.*f|",
        &[10.into(), 3.into(), rounds_up.into()],
        "'*' width and precision with %f",
    );
    check(
        b"-1.50e+03   |",
        b"%-*.*e|",
        &[12.into(), 2.into(), (-1500.0).into()],
        "negative '*' width left-justifies %e",
    );
    check(
        b"-1.50e+03   |",
        b"%*.*e|",
        &[(-12).into(), 2.into(), (-1500.0).into()],
        "a negative '*' width argument left-justifies %e",
    );
    check(
        b"0.000123457",
        b"%.*g",
        &[(-1).into(), 0.0001234567.into()],
        "negative '*' precision means the default",
    );
    check(
        b"0.500000 5.000000e-01",
        b"%lf %le",
        &[0.5.into(), 0.5.into()],
        "'l' has no effect on %f and %e",
    );
    check(
        b"7 2.67 x 0x1p+0",
        b"%d %.2f %s %a",
        &[7.into(), 2.675.into(), "x".into(), 1.0.into()],
        "floats mixed with other conversions",
    );
    check(b"0.5 1.5", b"%g %g", &[0.5f32.into(), 1.5f64.into()], "an f32 argument widens exactly");

    // A field longer than INT_MAX fails before anything is produced; one that just
    // fits is counted, not written.
    expect(
        snprintf(&mut [], b"%.2147483647f", &[1.0.into()]) == Err(Errno::EOVERFLOW),
        "a %f longer than INT_MAX fails with EOVERFLOW",
    );
    expect(
        snprintf(&mut [], b"%.2147483645f", &[1.0.into()]) == Ok(printf::MAX_LEN),
        "a %f of exactly INT_MAX bytes is counted",
    );
    let mut small = [b'z'; 8];
    expect(
        snprintf(&mut small, b"%.2147483645f", &[1.0.into()]) == Ok(printf::MAX_LEN)
            && &small == b"1.000000",
        "a %f of INT_MAX bytes stores what fits",
    );
    expect(
        snprintf(&mut small, b"%.2147483641e", &[1.0.into()]) == Ok(printf::MAX_LEN)
            && snprintf(&mut [], b"%.2147483642e", &[1.0.into()]) == Err(Errno::EOVERFLOW),
        "a %e is counted up to INT_MAX bytes",
    );
    expect(
        snprintf(&mut small, b"%.2147483640a", &[1.0.into()]) == Ok(printf::MAX_LEN)
            && &small == b"0x1.0000"
            && snprintf(&mut [], b"%.2147483641a", &[1.0.into()]) == Err(Errno::EOVERFLOW),
        "a %a is counted up to INT_MAX bytes",
    );

    // On a stream, the length check comes before the write: the 2 GiB field is
    // never written, only the "ab" before it.
    let mut f = match Stream::open(b"slop-float-stream", b"w") {
        Ok(f) => f,
        Err(_) => {
            expect(false, "open a stream for the stream overflow test");
            return;
        }
    };
    expect(
        printf::fprintf(&mut f, b"ab%2147483646d", &[1.into()]) == Err(Errno::EOVERFLOW),
        "fprintf past INT_MAX fails with EOVERFLOW",
    );
    expect(
        printf::fprintf(&mut f, b"%.3f|%E", &[(-0.0005).into(), 1e-310.into()]) == Ok(20),
        "fprintf of floats to a stream",
    );
    expect(f.close().is_ok(), "close after the float stream test");
    expect(
        fs::stat(b"slop-float-stream").is_ok_and(|st| st.st_size == 22),
        "only the bytes before the overflowing field were written",
    );
    if let Ok(mut f) = Stream::open(b"slop-float-stream", b"r") {
        let mut out = [0u8; 64];
        let n = f.read(&mut out);
        expect(&out[..n] == b"ab-0.001|1.000000E-310", "the stream holds the floats");
        expect(f.close().is_ok(), "close after reading the float stream");
    }
    expect(fs::unlink(b"slop-float-stream").is_ok(), "unlink the float stream file");
}

pub fn run() {
    test_table();
    test_by_hand();
}
