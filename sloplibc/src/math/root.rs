//! hypot and cbrt in `f32`, `f64` and [`F80`] (C17 7.12.7.3, 7.12.7.1, Annex F
//! F.10.4.3, F.10.4.1; D-018).
//!
//! hypot: with a >= b the magnitudes, both are scaled by 2^-e so that a is in [1, 2)
//! (exact); a^2 + b^2 is formed exactly as a pair from two Dekker products, its square
//! root taken in pairs and scaled back with one rounding, so neither the squares nor
//! the result overflow or underflow early. When b < a 2^-70 the result rounds to a.
//!
//! cbrt: x = m * 2^(3k) with m in [1, 8); Newton's method in the extended format, then
//! one Newton step in extended pairs (y^3 formed exactly), so exact cubes come out
//! exact.

use super::consts::CBRT_SEED;
use super::f80::{BIAS, F80};
use super::round::scale_round;
use super::xpair as xp;

const TWO: F80 = F80::from_i64(2);
const THREE: F80 = F80::from_i64(3);
const FOUR: F80 = F80::from_i64(4);

fn exponent(x: F80) -> i32 {
    x.exp_field() as i32 - BIAS
}

/// x * 2^k for a normal x and a result that stays normal.
fn scale(x: F80, k: i32) -> F80 {
    if k < -16382 {
        return x * F80::pow2(-16382) * F80::pow2(k + 16382);
    }
    if k > 16383 {
        return x * F80::pow2(16383) * F80::pow2(k - 16383);
    }
    x * F80::pow2(k)
}

pub fn hypotl(x: F80, y: F80) -> F80 {
    let mut a = x.abs();
    let mut b = y.abs();
    let mut extra = 0;

    if a == F80::INFINITY || b == F80::INFINITY {
        return F80::INFINITY; // even if the other is a NaN
    }
    if x.is_nan() || y.is_nan() {
        return x + y;
    }
    if a < b {
        (a, b) = (b, a);
    }
    if b == F80::ZERO {
        return a;
    }
    if exponent(a) - exponent(b) > 70 {
        return a; // a sqrt(1 + t^2), t^2/2 < 2^-141
    }
    // Both subnormal: scale up exactly. (The exponent field, not a < 2^-16382, so
    // that a pseudo-denormal is normalised by the multiplication as well.)
    if a.exp_field() == 0 {
        a *= F80::pow2(128);
        b *= F80::pow2(128);
        extra = -128;
    }
    let e = exponent(a);
    let a = scale(a, -e);
    let b = scale(b, -e); // >= 2^-71: still normal
    let s = xp::add(xp::two_prod(a, a), xp::two_prod(b, b));
    scale_round(xp::sqrt(s), e + extra)
}

pub fn cbrtl(x: F80) -> F80 {
    let mut ax = x.abs();
    let mut extra = 0;

    if x.is_nan() {
        return x + x;
    }
    if x == F80::ZERO || ax == F80::INFINITY {
        return x;
    }
    // Subnormal: 2^192 = (2^64)^3. (The exponent field, not ax < 2^-16382, so that a
    // pseudo-denormal is normalised by the multiplication as well.)
    if ax.exp_field() == 0 {
        ax *= F80::pow2(192);
        extra = -64;
    }
    let e = exponent(ax);
    let k = if e >= 0 { e / 3 } else { -((-e + 2) / 3) }; // floor(e / 3)
    let m = scale(ax, -3 * k); // in [1, 8)
    let mut y = if m < TWO {
        CBRT_SEED[0]
    } else if m < FOUR {
        CBRT_SEED[1]
    } else {
        CBRT_SEED[2]
    };
    for _ in 0..8 {
        y -= (y * y * y - m) / (THREE * y * y);
    }
    let y3 = xp::mul_ld(xp::two_prod(y, y), y);
    let yp = xp::add(xp::from(y), xp::from((m - y3.hi - y3.lo) / (THREE * y * y)));
    let y = scale(yp.hi, k + extra); // exact: the result is normal
    if x < F80::ZERO {
        -y
    } else {
        y
    }
}

pub fn hypot(x: f64, y: f64) -> f64 {
    hypotl(F80::from(x), F80::from(y)).to_f64()
}

pub fn hypotf(x: f32, y: f32) -> f32 {
    hypotl(F80::from(x), F80::from(y)).to_f32()
}

pub fn cbrt(x: f64) -> f64 {
    cbrtl(F80::from(x)).to_f64()
}

pub fn cbrtf(x: f32) -> f32 {
    cbrtl(F80::from(x)).to_f32()
}
