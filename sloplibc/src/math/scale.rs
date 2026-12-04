//! Exact helpers: frexp, ldexp, scalbn, modf for `f32`, `f64` and [`F80`] (C17
//! 7.12.6.4, 7.12.6.6, 7.12.6.12, 7.12.6.13; D-018).
//!
//! Each is implemented once on the x87 extended format. Every `f32` and `f64` is
//! exactly an `F80`, and frexp/modf results are representable in the argument's type,
//! so the narrower versions convert, call the extended version and convert back
//! exactly. scalbn rounds at most once (see [`scalbnl`] and the clamps below).
//!
//! Where C returns a second result through a pointer, these return a pair:
//! `frexp` gives `(fraction, exponent)` and `modf` gives `(fraction, integral part)`.
//!
//! x87 encodings with a non-zero exponent and a clear integer bit ("unnormals",
//! "pseudo-infinities", "pseudo-NaNs") are invalid operands to the x87 and are treated
//! as NaN: x + x turns them into the default NaN.

use super::f80::{BIAS, EXP_MAX, F80, INT_BIT, SIGN};

fn is_invalid_encoding(x: F80) -> bool {
    x.exp_field() != 0 && x.mant() & INT_BIT == 0
}

/// Splits `x` into a fraction in [1/2, 1) and a power of two: x = fraction * 2^exp.
/// Zeros, infinities and NaNs are returned as they are, with exponent 0.
pub fn frexpl(x: F80) -> (F80, i32) {
    let e = x.exp_field();
    let sign = x.se() & SIGN;
    let half_exponent = (BIAS - 1) as u16;

    if is_invalid_encoding(x) || e == EXP_MAX {
        return (x + x, 0); // NaN (quieted) or infinity; the exponent is unspecified
    }
    if e == 0 {
        if x.mant() == 0 {
            return (x, 0); // signed zero
        }
        // Subnormal (or pseudo-denormal with the integer bit set): value is
        // mant * 2^(-16382 - 63). Normalise so bit 63 is set.
        let shift = x.mant().leading_zeros();
        return (F80::from_bits(x.mant() << shift, sign | half_exponent), -16381 - shift as i32);
    }
    (F80::from_bits(x.mant(), sign | half_exponent), e as i32 - (BIAS - 1))
}

/// x * 2^n with one rounding. A shift beyond the exponent range is split: for large n
/// the first factor 2^16383 is exact or overflows; for very negative n the first
/// factor 2^(-16382 + 64) keeps any x >= 2^-64 normal (exact), and when x < 2^-64 the
/// exact result is below half the smallest subnormal, so both paths give zero. Only
/// the final multiplication can round.
pub fn scalbnl(x: F80, n: i32) -> F80 {
    let mut x = x;
    let mut n = n;

    if n > 16383 {
        x *= F80::pow2(16383);
        n -= 16383;
        if n > 16383 {
            x *= F80::pow2(16383);
            n -= 16383;
            if n > 16383 {
                n = 16383;
            }
        }
    } else if n < -16382 {
        x *= F80::pow2(-16382 + 64);
        n += 16382 - 64;
        if n < -16382 {
            x *= F80::pow2(-16382 + 64);
            n += 16382 - 64;
            if n < -16382 {
                n = -16382;
            }
        }
    }
    x * F80::pow2(n)
}

/// The same as [`scalbnl`]: the radix is 2.
pub fn ldexpl(x: F80, n: i32) -> F80 {
    scalbnl(x, n)
}

/// Splits `x` into `(fraction, integral part)`, both with the sign of `x`.
pub fn modfl(x: F80) -> (F80, F80) {
    let e = x.exp_field();
    let sign = x.se() & SIGN;
    let signed_zero = F80::from_bits(0, sign);

    if is_invalid_encoding(x) || (e == EXP_MAX && x.mant() != INT_BIT) {
        return (x + x, x + x); // NaN
    }
    if e == EXP_MAX {
        return (signed_zero, x); // infinity: integral part inf, fraction signed zero
    }
    let unbiased = e as i32 - BIAS;
    if unbiased < 0 {
        return (x, signed_zero); // |x| < 1, including zeros and subnormals
    }
    if unbiased >= 63 {
        return (signed_zero, x); // no fraction bits
    }
    let frac_mask = (1u64 << (63 - unbiased)) - 1;
    let ipart = F80::from_bits(x.mant() & !frac_mask, x.se());
    let frac = x - ipart; // exact: same sign, |frac| < 1, fits in x's precision
    if frac == F80::ZERO {
        return (signed_zero, ipart); // the zero fraction keeps x's sign
    }
    (frac, ipart)
}

pub fn frexp(x: f64) -> (f64, i32) {
    let (fraction, exp) = frexpl(F80::from(x));

    (fraction.to_f64(), exp)
}

pub fn frexpf(x: f32) -> (f32, i32) {
    let (fraction, exp) = frexpl(F80::from(x));

    (fraction.to_f32(), exp)
}

/// `f64`: |n| beyond 2200 cannot change the result (2^-1074 * 2^2200 overflows and
/// `f64::MAX` * 2^-2200 is below half the smallest subnormal), and within it the
/// product is exact in the extended format, so the only rounding is the conversion to
/// `f64`.
pub fn scalbn(x: f64, n: i32) -> f64 {
    (F80::from(x) * F80::pow2(n.clamp(-2200, 2200))).to_f64()
}

pub fn ldexp(x: f64, n: i32) -> f64 {
    scalbn(x, n)
}

/// `f32`: the same argument with 400 (2^-149 * 2^400 overflows; `f32::MAX` * 2^-400
/// is below half of 2^-149).
pub fn scalbnf(x: f32, n: i32) -> f32 {
    (F80::from(x) * F80::pow2(n.clamp(-400, 400))).to_f32()
}

pub fn ldexpf(x: f32, n: i32) -> f32 {
    scalbnf(x, n)
}

pub fn modf(x: f64) -> (f64, f64) {
    let (fraction, integral) = modfl(F80::from(x));

    (fraction.to_f64(), integral.to_f64())
}

pub fn modff(x: f32) -> (f32, f32) {
    let (fraction, integral) = modfl(F80::from(x));

    (fraction.to_f32(), integral.to_f32())
}
