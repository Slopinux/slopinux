//! atan, atan2, asin, acos in `f32`, `f64` and [`F80`] (C17 7.12.4.1-7.12.4.4, Annex F
//! F.10.1.1-F.10.1.4; D-018).
//!
//! Core: atan_ratio(n, d) = atan(n/d) for pairs n, d >= 0, not both zero. It divides
//! the smaller by the larger, so the argument t is in [0, 1] and nothing overflows;
//! when n > d it returns pi/2 - atan(d/n). For t, with c = j/64 the nearest table
//! point,
//!     atan t = atan c + atan u,   u = (t - c)/(1 + t c),   |u| <= 2^-7,
//! and atan u = u - u^3/3 + ... (10 terms; the first omitted one is below 2^-150).
//! asin x = atan(|x| / sqrt(1 - x^2)) and acos x = atan2(sqrt(1 - x^2), x), with
//! 1 - x^2 = (1 - x)(1 + x) formed exactly, so neither cancels near |x| = 1.

use super::consts::{ATAN_TAB, INV_ODD, PI, PI_2};
use super::f80::{BIAS, F80};
use super::round::nearest;
use super::xpair::{self as xp, Xpair};

const ATAN_TERMS: usize = 10;

const HALF: F80 = F80::pow2(-1);
/// 1.5
const THREE_HALVES: F80 = F80::from_bits(0xc000_0000_0000_0000, BIAS as u16);
const SIXTY_FOUR: F80 = F80::from_i64(64);

/// (-1)^n / (2n + 1) as a pair.
fn signed_inv_odd(n: usize) -> Xpair {
    if n & 1 != 0 {
        xp::neg(INV_ODD[n])
    } else {
        INV_ODD[n]
    }
}

/// atan(t) for a pair t in [0, 1].
fn atan_core(t: Xpair) -> Xpair {
    let j = nearest(t.hi * SIXTY_FOUR); // 0 .. 64
    let c = F80::from(j) / SIXTY_FOUR;
    let u = xp::div(xp::sub(t, xp::from(c)), xp::add(xp::from(F80::ONE), xp::mul_ld(t, c)));
    let u2 = xp::mul(u, u);
    let mut p = signed_inv_odd(ATAN_TERMS - 1);

    for n in (0..ATAN_TERMS - 1).rev() {
        p = xp::add(xp::mul(p, u2), signed_inv_odd(n));
    }
    xp::add(ATAN_TAB[j as usize], xp::mul(u, p))
}

/// a * 2^k exactly, for any k that keeps a normal (two steps when k < -16382).
fn scale_pow2(a: Xpair, k: i32) -> Xpair {
    if k < -16382 {
        return xp::scale(xp::scale(a, F80::pow2(-16382)), F80::pow2(k + 16382));
    }
    xp::scale(a, F80::pow2(k))
}

/// atan(n/d) for pairs n, d >= 0, not both zero. Both are first scaled by the same
/// power of two so that the larger is in [1, 2): the pair division's Veltkamp split
/// multiplies by 2^32 + 1 and must not overflow (atan of the largest finite number
/// would give NaN).
fn atan_ratio(n: Xpair, d: Xpair) -> Xpair {
    let big = if n.hi > d.hi { n.hi } else { d.hi };
    let e = big.exp_field() as i32 - BIAS;
    let n = scale_pow2(n, -e);
    let d = scale_pow2(d, -e);

    if n.hi <= d.hi {
        return atan_core(xp::div(n, d));
    }
    xp::sub(PI_2, atan_core(xp::div(d, n)))
}

/// sqrt(1 - x^2) for 0 <= ax <= 1, as a pair. 1 - x^2 = (1 - |x|)(1 + |x|): 1 - |x| is
/// exact for |x| >= 1/2, and for smaller |x| the pair sum keeps it exact too.
fn sqrt_one_minus_square(ax: F80) -> Xpair {
    xp::sqrt(xp::mul(xp::two_sum(F80::ONE, -ax), xp::two_sum(F80::ONE, ax)))
}

pub fn atanl(x: F80) -> F80 {
    let ax = x.abs();

    if x.is_nan() {
        return x + x;
    }
    if ax < F80::pow2(-70) {
        return x; // atan x rounds to x; keeps -0
    }
    let a = if ax == F80::INFINITY {
        PI_2
    } else {
        atan_ratio(xp::from(ax), xp::from(F80::ONE))
    };
    (if x < F80::ZERO { xp::neg(a) } else { a }).hi
}

/// The angle of the point (x, y), in [-pi, pi].
pub fn atan2l(y: F80, x: F80) -> F80 {
    let inf = F80::INFINITY;
    let mut ay = y.abs();
    let mut ax = x.abs();
    let ny = y.signbit();
    let nx = x.signbit();

    if x.is_nan() || y.is_nan() {
        return x + y;
    }
    let a = if y == F80::ZERO {
        // +-0 or +-pi, by the sign of x
        if nx {
            PI
        } else {
            xp::from(F80::ZERO)
        }
    } else if x == F80::ZERO {
        PI_2
    } else if ay == inf {
        // +-pi/4, +-pi/2, +-3pi/4
        if ax == inf {
            xp::mul_ld(PI_2, if nx { THREE_HALVES } else { HALF })
        } else {
            PI_2
        }
    } else if ax == inf {
        if nx {
            PI
        } else {
            xp::from(F80::ZERO)
        }
    } else {
        // Biased exponents (0 for subnormals, which only makes them smaller).
        let ey = ay.exp_field() as i32;
        let ex = ax.exp_field() as i32;

        if ey - ex < -16300 {
            // |y/x| < 2^-16299: atan(t) = t - t^3/3 rounds as t does. One division
            // is correctly rounded, also into the subnormal range.
            if !nx {
                return if ny { -(ay / ax) } else { ay / ax };
            }
            PI // pi - tiny rounds to pi
        } else if ey - ex > 16300 {
            PI_2 // pi/2 -+ (less than 2^-16299)
        } else {
            // A subnormal operand: the other is below 2^-82 here, so scaling both by
            // 2^128 is exact and cannot overflow.
            if ey == 0 || ex == 0 {
                ay *= F80::pow2(128);
                ax *= F80::pow2(128);
            }
            let a = atan_ratio(xp::from(ay), xp::from(ax));
            if nx {
                xp::sub(PI, a)
            } else {
                a
            }
        }
    };
    (if ny { xp::neg(a) } else { a }).hi
}

pub fn asinl(x: F80) -> F80 {
    let ax = x.abs();

    if x.is_nan() {
        return x + x;
    }
    if ax > F80::ONE {
        return F80::NAN; // domain error, including inf
    }
    if ax < F80::pow2(-70) {
        return x; // asin x rounds to x; keeps -0
    }
    let a = atan_ratio(xp::from(ax), sqrt_one_minus_square(ax));
    (if x < F80::ZERO { xp::neg(a) } else { a }).hi
}

pub fn acosl(x: F80) -> F80 {
    let ax = x.abs();

    if x.is_nan() {
        return x + x;
    }
    if ax > F80::ONE {
        return F80::NAN;
    }
    if x == F80::ONE {
        return F80::ZERO;
    }
    let mut a = atan_ratio(sqrt_one_minus_square(ax), xp::from(ax));
    if x < F80::ZERO {
        a = xp::sub(PI, a);
    }
    a.hi
}

pub fn atan(x: f64) -> f64 {
    atanl(F80::from(x)).to_f64()
}

pub fn atanf(x: f32) -> f32 {
    atanl(F80::from(x)).to_f32()
}

pub fn asin(x: f64) -> f64 {
    asinl(F80::from(x)).to_f64()
}

pub fn asinf(x: f32) -> f32 {
    asinl(F80::from(x)).to_f32()
}

pub fn acos(x: f64) -> f64 {
    acosl(F80::from(x)).to_f64()
}

pub fn acosf(x: f32) -> f32 {
    acosl(F80::from(x)).to_f32()
}

pub fn atan2(y: f64, x: f64) -> f64 {
    atan2l(F80::from(y), F80::from(x)).to_f64()
}

pub fn atan2f(y: f32, x: f32) -> f32 {
    atan2l(F80::from(y), F80::from(x)).to_f32()
}
