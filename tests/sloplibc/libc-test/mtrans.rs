//! Tests for the transcendental maths functions and exact helpers (D-018): the
//! generated table in `mtrans_cases.rs`, in `f32`, `f64` and `F80`, plus checks of the
//! x87 control word, of the `F80` arithmetic and of the extended-pair arithmetic the
//! functions are built on.
//!
//! A table result passes when it equals the case's lo or hi neighbour bit for bit
//! (error below 1 ulp; lo == hi for exact operations); a NaN lo accepts any NaN.

use core::arch::asm;

use sloplibc::math::{self, xpair as xp, F80};

use crate::harness::expect;
use crate::math::Msg;

#[path = "mtrans_cases.rs"]
mod cases;

use cases::{Case, Val};

const INT_BIT: u64 = 0x8000_0000_0000_0000;

fn val(v: Val) -> F80 {
    F80::from_bits(v.0, v.1)
}

fn is_nan_val(v: Val) -> bool {
    v.1 & 0x7fff == 0x7fff && v.0 != INT_BIT
}

fn same_bits(x: F80, v: Val) -> bool {
    x.mant() == v.0 && x.se() == v.1
}

/// Result accepted: any NaN for a NaN expectation, else bit-equal to lo or hi.
fn accepted(got: F80, lo: Val, hi: Val) -> bool {
    if is_nan_val(lo) {
        return got.is_nan();
    }
    same_bits(got, lo) || same_bits(got, hi)
}

static TYPE_NAMES: [&str; 3] = ["float", "double", "long double"];

/// Runs one case: the result, frexp's exponent (else 0) and modf's integral part
/// (else 0), all widened exactly to `F80`.
fn run_case(c: &Case) -> (F80, i32, F80) {
    let &(op, ty, n, a, b, ..) = c;
    let a = val(a);

    if op >= cases::FIRST_BINARY {
        let (f, d, l) = cases::BINARY[(op - cases::FIRST_BINARY) as usize];
        let b = val(b);
        let r = match ty {
            cases::FLOAT => F80::from(f(a.to_f32(), b.to_f32())),
            cases::DOUBLE => F80::from(d(a.to_f64(), b.to_f64())),
            _ => l(a, b),
        };
        return (r, 0, F80::ZERO);
    }
    if op >= cases::FIRST_UNARY {
        let (f, d, l) = cases::UNARY[(op - cases::FIRST_UNARY) as usize];
        let r = match ty {
            cases::FLOAT => F80::from(f(a.to_f32())),
            cases::DOUBLE => F80::from(d(a.to_f64())),
            _ => l(a),
        };
        return (r, 0, F80::ZERO);
    }
    match ty {
        cases::FLOAT => {
            let x = a.to_f32();
            match op {
                cases::FREXP => {
                    let (r, e) = math::frexpf(x);
                    (F80::from(r), e, F80::ZERO)
                }
                cases::LDEXP => (F80::from(math::ldexpf(x, n)), 0, F80::ZERO),
                cases::SCALBN => (F80::from(math::scalbnf(x, n)), 0, F80::ZERO),
                _ => {
                    let (r, ip) = math::modff(x);
                    (F80::from(r), 0, F80::from(ip))
                }
            }
        }
        cases::DOUBLE => {
            let x = a.to_f64();
            match op {
                cases::FREXP => {
                    let (r, e) = math::frexp(x);
                    (F80::from(r), e, F80::ZERO)
                }
                cases::LDEXP => (F80::from(math::ldexp(x, n)), 0, F80::ZERO),
                cases::SCALBN => (F80::from(math::scalbn(x, n)), 0, F80::ZERO),
                _ => {
                    let (r, ip) = math::modf(x);
                    (F80::from(r), 0, F80::from(ip))
                }
            }
        }
        _ => match op {
            cases::FREXP => {
                let (r, e) = math::frexpl(a);
                (r, e, F80::ZERO)
            }
            cases::LDEXP => (math::ldexpl(a, n), 0, F80::ZERO),
            cases::SCALBN => (math::scalbnl(a, n), 0, F80::ZERO),
            _ => {
                let (r, ip) = math::modfl(a);
                (r, 0, ip)
            }
        },
    }
}

fn report_bad(c: &Case, got: F80, why: &str) {
    let &(op, ty, n, a, b, lo, hi, _) = c;
    let ty = TYPE_NAMES.get(ty as usize).copied().unwrap_or("?");
    let op = cases::OP_NAMES.get(op as usize).copied().unwrap_or("?");

    let msg = Msg::new(format_args!(
        "{ty} {op}({:016x}:{:04x}, {:016x}:{:04x}, n={n}): {why}; got {:016x}:{:04x}, \
         want {:016x}:{:04x} or {:016x}:{:04x}",
        a.0,
        a.1,
        b.0,
        b.1,
        got.mant(),
        got.se(),
        lo.0,
        lo.1,
        hi.0,
        hi.1
    ));
    expect(false, msg.as_str());
}

fn test_table() {
    let mut bad = 0usize;
    let mut per_type = [0usize; 3];

    for c in cases::CASES.iter() {
        let &(op, ty, n, _, _, lo, hi, out2) = c;
        let (got, n2, ip) = run_case(c);

        if let Some(count) = per_type.get_mut(ty as usize) {
            *count += 1;
        }
        let why = if !accepted(got, lo, hi) {
            Some("result")
        } else if op == cases::FREXP && n2 != n {
            Some("exponent")
        } else if op == cases::MODF && !accepted(ip, out2, out2) {
            Some("integral part")
        } else {
            None
        };
        if let Some(why) = why {
            if bad < 10 {
                report_bad(c, got, why);
            }
            bad += 1;
        }
    }
    expect(
        per_type.iter().all(|&count| count > 500),
        "the maths table covers all three types",
    );
    expect(bad == 0, "every generated maths case is within 1 ulp");
}

/// The x87 control word.
fn control_word() -> u16 {
    let mut cw = 0u16;
    // SAFETY: `fnstcw` stores the control word into the live local `cw` and changes
    // nothing else.
    unsafe {
        asm!("fnstcw word ptr [{cw}]", cw = in(reg) &mut cw, options(nostack, preserves_flags));
    }
    cw
}

/// Precision control 11 (64-bit), rounding control 00 (nearest). The extended pairs
/// rely on it (D-018).
fn test_control_word() {
    let cw = control_word();

    expect((cw >> 8) & 3 == 3, "x87 precision control is 64-bit");
    expect((cw >> 10) & 3 == 0, "x87 rounds to nearest");
}

/// The x87 operations the maths functions are written in: one rounding per operation
/// to the 64-bit significand, comparisons that are false for NaN, exact conversions.
fn test_f80() {
    let one = F80::ONE;
    let two = F80::from_i64(2);
    let three = F80::from_i64(3);
    let e63 = F80::pow2(-63);
    let e64 = F80::pow2(-64);

    // 1 + 2^-64 is a tie between 1 and 1 + 2^-63 (ties to even); 1 + 2^-63 is exact.
    expect(same_bits(one + e64, (INT_BIT, 0x3fff)), "F80 addition rounds ties to even");
    expect(same_bits(one + e63, (INT_BIT | 1, 0x3fff)), "F80 addition keeps 64 bits");
    expect(same_bits(one / three, (0xaaaa_aaaa_aaaa_aaab, 0x3ffd)), "F80 division rounds once");
    expect(same_bits(two.sqrt(), (0xb504_f333_f9de_6484, 0x3fff)), "F80 square root");
    expect(same_bits(three * three - two, (0xe000_0000_0000_0000, 0x4001)), "F80 mul and sub");
    expect(same_bits(-one, (INT_BIT, 0xbfff)) && same_bits(-F80::ZERO, (0, 0x8000)), "F80 negation");

    let nan = F80::NAN;
    let neg_nan = -F80::NAN;
    let comparisons = [nan < one, nan > one, nan <= one, nan >= one, nan == neg_nan];
    expect(
        !comparisons.contains(&true) && nan != neg_nan && nan.partial_cmp(&nan).is_none(),
        "F80 comparisons with a NaN are false",
    );
    let below = F80::NEG_ZERO < F80::ZERO;
    expect(F80::NEG_ZERO == F80::ZERO && !below, "F80 -0 equals +0");
    expect(one < two && three > two && one <= F80::ONE && -two < one, "F80 ordering");
    expect(
        F80::from_bits(INT_BIT >> 1, 0x3fff).is_nan() && !F80::INFINITY.is_nan(),
        "an F80 unnormal compares unordered",
    );

    expect(
        same_bits(F80::from_i64(i64::MIN), (INT_BIT, 0xc03e))
            && same_bits(F80::from_u64(u64::MAX), (u64::MAX, 0x403e))
            && same_bits(F80::from_i64(0), (0, 0)),
        "F80 from 64-bit integers is exact",
    );
    expect(
        same_bits(F80::from(f64::MIN_POSITIVE / 4.0), (INT_BIT, 0x3bff))
            && same_bits(F80::from(-1.5f32), (0xc000_0000_0000_0000, 0xbfff)),
        "F80 from f64 and f32 is exact",
    );
    // 1 + 2^-53 is a tie for f64 (to even: 1); 1 + 2^-53 + 2^-63 rounds up.
    expect(
        (one + F80::pow2(-53)).to_f64() == 1.0
            && (one + F80::pow2(-53) + e63).to_f64() == 1.0 + f64::EPSILON
            && (one + F80::pow2(-24)).to_f32() == 1.0
            && F80::from_bits(u64::MAX, 0x7ffe).to_f64() == f64::INFINITY,
        "F80 to f64 and f32 rounds once, to nearest even",
    );
    let cw = control_word();
    expect(
        F80::from_bits(0xe000_0000_0000_0000, 0xc000).to_i64_trunc() == -3
            && F80::from_bits(0xe000_0000_0000_0000, 0x4000).to_i64_trunc() == 3
            && F80::pow2(63).to_i64_trunc() == i64::MIN,
        "F80 to i64 truncates toward zero",
    );
    expect(control_word() == cw, "F80 to i64 restores the control word");
}

fn test_pairs() {
    let one = F80::ONE;
    let tiny = F80::pow2(-80);
    let e63 = F80::pow2(-63);
    let mut s = xp::two_sum(one, tiny);
    let mut p = xp::two_prod(one + e63, one + e63);
    let third = xp::div(xp::from(one), xp::from(F80::from_i64(3)));
    let back = xp::sub(xp::mul_ld(third, F80::from_i64(3)), xp::from(one));
    let err = if back.hi < F80::ZERO { -back.hi } else { back.hi };

    expect(s.hi == one && s.lo == tiny, "TwoSum keeps the part below the ulp");
    s = xp::two_sum(tiny, one);
    expect(s.hi == one && s.lo == tiny, "TwoSum works in either order");
    // (1 + 2^-63)^2 = 1 + 2^-62 + 2^-126
    expect(
        p.hi == one + F80::pow2(-62) && p.lo == F80::pow2(-126),
        "Dekker product is exact",
    );
    expect(err <= F80::pow2(-120), "1/3 in extended pairs times 3 is 1 to 2^-120");
    // (1 + t)(1 + t) with t = 2^-80 is 1 + 2^-79 + 2^-160. The cross terms are kept;
    // lo * lo (2^-160) is below the pair's precision (about 2^-128 relative to 1) and
    // is dropped by design.
    p = xp::mul(xp::two_sum(one, tiny), xp::two_sum(one, tiny));
    expect(p.hi == one && p.lo == F80::pow2(-79), "pair product keeps the cross terms");
}

/// A pseudo-denormal (exponent field 0 with the integer bit set) is the x87's other
/// encoding of a number in [2^-16382, 2^-16381): every function must treat it as that
/// number. Regression: a subnormal test of x < 2^-16382 lets it through to the log
/// reduction, which then reads the exponent field as -16383 and, for a significand of
/// 1.43 or more, indexes past its table (a panic).
fn test_pseudo_denormal() {
    let pd = F80::from_bits(0xc000_0000_0000_0000, 0); // 1.5 * 2^-16382
    let normal = F80::from_bits(0xc000_0000_0000_0000, 1); // the same number
    let half = F80::pow2(-1);
    let same = |a: F80, b: F80| a.mant() == b.mant() && a.se() == b.se();

    expect(pd == normal, "a pseudo-denormal equals its normal encoding");
    expect(
        same(math::logl(pd), math::logl(normal))
            && same(math::log2l(pd), math::log2l(normal))
            && same(math::log10l(pd), math::log10l(normal)),
        "log of a pseudo-denormal",
    );
    expect(same(math::powl(pd, half), math::powl(normal, half)), "pow of a pseudo-denormal");
    expect(
        same(math::cbrtl(pd), math::cbrtl(normal))
            && same(math::hypotl(pd, pd), math::hypotl(normal, normal)),
        "cbrt and hypot of a pseudo-denormal",
    );
}

pub fn run() {
    let cw = control_word();

    test_control_word();
    test_f80();
    test_pairs();
    test_pseudo_denormal();
    test_table();
    expect(control_word() == cw, "the maths functions leave the x87 control word unchanged");
}
