//! Exact `f64` functions (C17 7.12), D-016. They work on the IEEE 754 binary64 bit
//! pattern: sign (1 bit), biased exponent (11), fraction (52). No libm and no compiler
//! runtime helpers are used.

use core::arch::asm;

const SIGN_BIT: u64 = 0x8000_0000_0000_0000;
const FRAC_MASK: u64 = 0x000f_ffff_ffff_ffff;
const IMPLICIT: u64 = 0x0010_0000_0000_0000;
const INF_BITS: u64 = 0x7ff0_0000_0000_0000;

/// Unbiased exponent; 1024 for inf/NaN, -1023 for zero/subnormal.
fn exponent_of(u: u64) -> i32 {
    ((u >> 52) & 0x7ff) as i32 - 1023
}

fn is_nan_bits(u: u64) -> bool {
    (u & !SIGN_BIT) > INF_BITS
}

pub fn fabs(x: f64) -> f64 {
    f64::from_bits(x.to_bits() & !SIGN_BIT)
}

/// The magnitude of `x` with the sign of `y`.
pub fn copysign(x: f64, y: f64) -> f64 {
    f64::from_bits((x.to_bits() & !SIGN_BIT) | (y.to_bits() & SIGN_BIT))
}

pub fn trunc(x: f64) -> f64 {
    let u = x.to_bits();
    let e = exponent_of(u);

    if e >= 52 {
        return x; // already an integer, or inf/NaN
    }
    if e < 0 {
        return f64::from_bits(u & SIGN_BIT); // |x| < 1: signed zero
    }
    f64::from_bits(u & !(FRAC_MASK >> e))
}

pub fn floor(x: f64) -> f64 {
    let t = trunc(x);

    // t is an integer below 2^52 here, so t - 1 is exact.
    if t != x && x < 0.0 {
        return t - 1.0;
    }
    t
}

pub fn ceil(x: f64) -> f64 {
    let t = trunc(x);

    if t != x && x > 0.0 {
        return t + 1.0;
    }
    t // keeps the sign of -0.5 -> -0.0
}

/// Rounds to the nearest integer, halfway cases away from zero.
pub fn round(x: f64) -> f64 {
    let mut u = x.to_bits();
    let e = exponent_of(u);

    if e >= 52 {
        return x;
    }
    if e < -1 {
        return f64::from_bits(u & SIGN_BIT); // |x| < 0.5
    }
    if e == -1 {
        return f64::from_bits((u & SIGN_BIT) | 0x3ff0_0000_0000_0000); // 0.5 <= |x| < 1
    }
    // Add half a unit to the magnitude, then drop the fraction bits; a carry moves
    // into the exponent correctly (1.5 -> 2.0).
    let mask = FRAC_MASK >> e;
    u += (mask + 1) >> 1;
    f64::from_bits(u & !mask)
}

/// The exact remainder x - n*y, with n = trunc(x/y), by long division of the integer
/// mantissas. The result always fits in an `f64`, so no rounding is involved.
pub fn fmod(x: f64, y: f64) -> f64 {
    let sign = x.to_bits() & SIGN_BIT;
    let ux = x.to_bits() & !SIGN_BIT;
    let uy = y.to_bits() & !SIGN_BIT;

    if is_nan_bits(ux) || is_nan_bits(uy) || ux >= INF_BITS || uy == 0 {
        return f64::NAN; // NaN argument, x infinite, or y zero
    }
    if ux < uy {
        return x; // |x| < |y|, also covers y infinite
    }
    if ux == uy {
        return f64::from_bits(sign);
    }

    // value = m * 2^(e - 1075). y is normalised to m in [2^52, 2^53). x need not be:
    // the division below only needs mx < 2 * my at each step, which a subnormal
    // x (below 2^52) already satisfies.
    let mut ex = (ux >> 52) as i32;
    let mut ey = (uy >> 52) as i32;
    let mut mx;
    let mut my;
    if ex == 0 {
        mx = ux;
        ex = 1;
    } else {
        mx = (ux & FRAC_MASK) | IMPLICIT;
    }
    if ey == 0 {
        my = uy;
        ey = 1;
        while my < IMPLICIT {
            my <<= 1;
            ey -= 1;
        }
    } else {
        my = (uy & FRAC_MASK) | IMPLICIT;
    }

    while ex > ey {
        if mx >= my {
            mx -= my;
        }
        mx <<= 1; // mx < 2 * my < 2^54: no overflow
        ex -= 1;
    }
    if mx >= my {
        mx -= my;
    }
    if mx == 0 {
        return f64::from_bits(sign);
    }
    while mx < IMPLICIT {
        mx <<= 1;
        ex -= 1;
    }
    if ex >= 1 {
        return f64::from_bits(sign | ((ex as u64) << 52) | (mx & FRAC_MASK));
    }
    // Subnormal result: the shifted-out bits are zero, since the result is a
    // multiple of y's smallest unit (which also keeps the shift below 53).
    f64::from_bits(sign | (mx >> (1 - ex)))
}

/// IEEE 754 requires a correctly rounded square root; SSE2 `sqrtsd` provides it.
pub fn sqrt(x: f64) -> f64 {
    let r: f64;
    // SAFETY: `sqrtsd` only reads and writes the two named SSE registers (it may set
    // exception flags in MXCSR, so `preserves_flags` is not claimed).
    unsafe {
        asm!(
            "sqrtsd {r}, {x}",
            x = in(xmm_reg) x,
            r = lateout(xmm_reg) r,
            options(pure, nomem, nostack),
        );
    }
    r
}

/// Signaling NaN: a NaN whose quiet bit (the top fraction bit) is clear.
fn is_snan(x: f64) -> bool {
    let u = x.to_bits();

    is_nan_bits(u) && u & 0x0008_0000_0000_0000 == 0
}

fn is_nan(x: f64) -> bool {
    is_nan_bits(x.to_bits())
}

fn signbit(x: f64) -> bool {
    x.to_bits() & SIGN_BIT != 0
}

/// The smaller argument.
///
/// A quiet NaN argument is ignored if the other is a number; a signaling NaN gives a
/// quiet NaN (IEEE 754-2008 minNum/maxNum, adopted by C's TS 18661-1). -0 counts as
/// less than +0, the behaviour C17 F.10.9.2 calls ideal. x + y quiets the NaN.
pub fn fmin(x: f64, y: f64) -> f64 {
    if is_snan(x) || is_snan(y) {
        return x + y;
    }
    if is_nan(x) {
        return y;
    }
    if is_nan(y) {
        return x;
    }
    if x == y {
        return if signbit(x) { x } else { y };
    }
    if x < y {
        x
    } else {
        y
    }
}

/// The larger argument; NaNs and signed zeros as in [`fmin`].
pub fn fmax(x: f64, y: f64) -> f64 {
    if is_snan(x) || is_snan(y) {
        return x + y;
    }
    if is_nan(x) {
        return y;
    }
    if is_nan(y) {
        return x;
    }
    if x == y {
        return if signbit(x) { y } else { x };
    }
    if x > y {
        x
    } else {
        y
    }
}
