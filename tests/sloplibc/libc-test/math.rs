//! Tests for the exact `f64` maths functions and the classification functions (D-016):
//! the generated table in `math_cases.rs`, plus hand-written classification checks.

use core::fmt::{self, Write};
use core::num::FpCategory;

use sloplibc::math::{self, F80};

use crate::harness::expect;

#[path = "math_cases.rs"]
mod cases;

/// A failure message formatted on the stack (`alloc::format!` would need the unwinding
/// runtime that the toolchain's prebuilt `alloc` refers to). Longer text is cut off.
pub(crate) struct Msg {
    buf: [u8; 256],
    len: usize,
}

impl Msg {
    pub(crate) fn new(args: fmt::Arguments<'_>) -> Msg {
        let mut msg = Msg { buf: [0; 256], len: 0 };
        let _ = msg.write_fmt(args);
        msg
    }

    pub(crate) fn as_str(&self) -> &str {
        // Only whole `str` pieces are copied, but the cut can split a character.
        match core::str::from_utf8(&self.buf[..self.len]) {
            Ok(s) => s,
            Err(e) => core::str::from_utf8(&self.buf[..e.valid_up_to()]).unwrap_or(""),
        }
    }
}

impl Write for Msg {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let take = s.len().min(self.buf.len() - self.len);
        self.buf[self.len..self.len + take].copy_from_slice(&s.as_bytes()[..take]);
        self.len += take;
        Ok(())
    }
}

static NAMES: [&str; 10] =
    ["floor", "ceil", "trunc", "round", "fabs", "sqrt", "fmod", "fmin", "fmax", "copysign"];

fn nan_bits(u: u64) -> bool {
    u & 0x7fff_ffff_ffff_ffff > 0x7ff0_0000_0000_0000
}

fn run_case(op: u8, a: f64, b: f64) -> f64 {
    match op {
        cases::FLOOR => math::floor(a),
        cases::CEIL => math::ceil(a),
        cases::TRUNC => math::trunc(a),
        cases::ROUND => math::round(a),
        cases::FABS => math::fabs(a),
        cases::SQRT => math::sqrt(a),
        cases::FMOD => math::fmod(a, b),
        cases::FMIN => math::fmin(a, b),
        cases::FMAX => math::fmax(a, b),
        _ => math::copysign(a, b),
    }
}

fn test_table() {
    let mut bad = 0usize;

    for &(op, a, b, want) in cases::CASES.iter() {
        let got = run_case(op, f64::from_bits(a), f64::from_bits(b)).to_bits();
        // Bit-exact, except that any NaN matches a NaN.
        let ok = if nan_bits(want) { nan_bits(got) } else { got == want };

        if !ok {
            if bad < 10 {
                let name = NAMES.get(op as usize).copied().unwrap_or("?");
                let msg = Msg::new(format_args!(
                    "{name}({a:016x}, {b:016x}): want {want:016x} got {got:016x}"
                ));
                expect(false, msg.as_str());
            }
            bad += 1;
        }
    }
    expect(cases::CASES.len() > 3000, "the math table is present");
    expect(bad == 0, "every generated math case matches");
}

fn test_classification() {
    let zero = 0.0f64;
    let sub = f64::from_bits(1);
    let (nan, inf) = (f64::NAN, f64::INFINITY);

    expect(math::isnan(nan) && !math::isnan(1.0f64) && !math::isnan(inf), "isnan");
    expect(math::isinf(inf) && math::isinf(-inf) && !math::isinf(1e308f64), "isinf");
    expect(
        math::isfinite(1e308f64) && !math::isfinite(inf) && !math::isfinite(nan),
        "isfinite",
    );
    expect(math::isnormal(1.0f64) && !math::isnormal(sub) && !math::isnormal(zero), "isnormal");
    expect(
        math::signbit(-0.0f64) && !math::signbit(0.0f64) && math::signbit(-inf),
        "signbit",
    );
    expect(
        math::fpclassify(nan) == FpCategory::Nan
            && math::fpclassify(-inf) == FpCategory::Infinite
            && math::fpclassify(-0.0f64) == FpCategory::Zero
            && math::fpclassify(sub) == FpCategory::Subnormal
            && math::fpclassify(2.5f64) == FpCategory::Normal,
        "fpclassify",
    );

    // f32: the same categories from the binary32 encoding.
    expect(
        math::fpclassify(f32::NAN) == FpCategory::Nan
            && math::fpclassify(f32::NEG_INFINITY) == FpCategory::Infinite
            && math::fpclassify(-0.0f32) == FpCategory::Zero
            && math::fpclassify(f32::from_bits(1)) == FpCategory::Subnormal
            && math::fpclassify(f32::MAX) == FpCategory::Normal
            && math::signbit(-0.0f32)
            && !math::signbit(f32::NAN),
        "f32 classification",
    );

    // F80: the x87's own reading of the encoding, including the encodings that only
    // the 80-bit format has.
    let int_bit = 0x8000_0000_0000_0000u64;
    expect(
        math::fpclassify(F80::NAN) == FpCategory::Nan
            && math::fpclassify(F80::NEG_INFINITY) == FpCategory::Infinite
            && math::fpclassify(F80::NEG_ZERO) == FpCategory::Zero
            && math::fpclassify(F80::from_bits(1, 0)) == FpCategory::Subnormal
            && math::fpclassify(F80::ONE) == FpCategory::Normal
            && math::signbit(F80::NEG_ZERO)
            && !math::signbit(F80::ONE),
        "F80 classification",
    );
    expect(
        math::isnan(F80::from_bits(int_bit >> 1, 0x3fff))
            && math::isnan(F80::from_bits(0, 0x7fff))
            && !math::isinf(F80::from_bits(0, 0x7fff)),
        "F80 unnormals and pseudo-infinities are NaNs",
    );
    expect(
        math::fpclassify(F80::from_bits(int_bit, 0)) == FpCategory::Subnormal
            && math::isfinite(F80::from_bits(int_bit, 0)),
        "an F80 pseudo-denormal is a subnormal operand",
    );
}

pub fn run() {
    test_table();
    test_classification();
}
