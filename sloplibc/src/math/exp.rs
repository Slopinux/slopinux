//! exp, exp2, expm1 in `f32`, `f64` and [`F80`] (C17 7.12.6.1-7.12.6.3, Annex F
//! F.10.3.1-F.10.3.3; D-018).
//!
//! Core: e^x = 2^q * 2^(j/64) * e^r with k = round(x * 64/ln 2), j = k mod 64,
//! q = (k - j)/64 and r = x - k * ln(2)/64, |r| <= ln(2)/128 + tiny. ln(2)/64 is held
//! as c1 + c2 + c3 (c1 with 40 bits, so k * c1 is exact and x - k * c1 is exact by
//! Sterbenz's lemma); r is formed as an extended pair. e^r - 1 is a Taylor series with
//! 1/n! coefficients (17 terms: the first omitted term is below 2^-140 relative).
//! The extended result is the pair rounded once ([`scale_round`]); `f64` and `f32`
//! round that again, which stays below 1 ulp because the extended format carries 11 or
//! 40 more bits.

use super::consts::{
    EXP2_TAB, EXPM1_SERIES_MAX, EXP_N, INV_FACT, LN2, LN2_N_C1, LN2_N_C2, LN2_N_C3, N_LN2,
};
use super::f80::F80;
use super::round::{nearest, scale_round};
use super::xpair::{self as xp, Xpair};

const EXPM1_TERMS: usize = 17;

const N: F80 = F80::from_i64(EXP_N);
/// e^11357 is above the largest finite number.
const OVERFLOW: F80 = F80::from_i64(11357);
/// e^-11500 is below half the least subnormal.
const UNDERFLOW: F80 = F80::from_i64(-11500);

/// e^r - 1 for a pair |r| <= 0.0055 (the exp reduction interval), to about 2^-126
/// relative.
pub(super) fn expm1_series(r: Xpair) -> Xpair {
    let mut s = INV_FACT[EXPM1_TERMS];

    for n in (1..EXPM1_TERMS).rev() {
        s = xp::add(xp::mul(s, r), INV_FACT[n]);
    }
    xp::mul(s, r)
}

/// 2^(j/64) * e^r as a pair.
fn scale_by_table(j: i64, r: Xpair) -> Xpair {
    let t = EXP2_TAB[j as usize];

    xp::add(t, xp::mul(t, expm1_series(r)))
}

/// e^z = result * 2^m for a pair z = z.hi + z.lo with |z.hi| <= 11500; the result is
/// in about [0.99, 2.02).
pub(super) fn reduced_pair(z: Xpair) -> (Xpair, i32) {
    let k = nearest(z.hi * N_LN2);
    let kf = F80::from(k);
    let j = k & (EXP_N - 1); // 0 .. 63, also for a negative k (two's complement)
    let m = ((k - j) / EXP_N) as i32;

    let mut r = xp::two_sum(z.hi - kf * LN2_N_C1, z.lo); // the difference is exact
    r = xp::sub(r, xp::two_prod(kf, LN2_N_C2));
    r = xp::sub(r, xp::from(kf * LN2_N_C3));
    (scale_by_table(j, r), m)
}

/// e^x = result * 2^m for |x| <= 11500, result in about [0.99, 2.02).
pub(super) fn reduced(x: F80) -> (Xpair, i32) {
    reduced_pair(xp::from(x))
}

pub fn expl(x: F80) -> F80 {
    if x.is_nan() {
        return x + x;
    }
    if x > OVERFLOW {
        return F80::INFINITY; // also for +inf
    }
    if x < UNDERFLOW {
        return F80::ZERO; // also for -inf
    }
    let (v, m) = reduced(x);
    scale_round(v, m)
}

pub fn exp(x: f64) -> f64 {
    expl(F80::from(x)).to_f64()
}

pub fn expf(x: f32) -> f32 {
    expl(F80::from(x)).to_f32()
}

pub fn exp2l(x: F80) -> F80 {
    if x.is_nan() {
        return x + x;
    }
    if x >= F80::from_i64(16384) {
        return F80::INFINITY;
    }
    if x < F80::from_i64(-16500) {
        return F80::ZERO;
    }
    let k = nearest(x * N); // x * 64 is exact
    let j = k & (EXP_N - 1);
    // r = x - k/64 is exact; e^(r ln 2) with r ln 2 as a pair.
    let r = xp::mul(xp::from(x - F80::from(k) / N), LN2);
    scale_round(scale_by_table(j, r), ((k - j) / EXP_N) as i32)
}

pub fn exp2(x: f64) -> f64 {
    exp2l(F80::from(x)).to_f64()
}

pub fn exp2f(x: f32) -> f32 {
    exp2l(F80::from(x)).to_f32()
}

pub fn expm1l(x: F80) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };
    let fifty = F80::from_i64(50);

    if x.is_nan() {
        return x + x;
    }
    if x > OVERFLOW {
        return F80::INFINITY;
    }
    if x < -fifty {
        return -F80::ONE; // e^x < 2^-72: the result rounds to -1; also for -inf
    }
    if ax <= F80::pow2(-70) {
        return x; // x^2/2 is below half an ulp of x; keeps -0
    }
    if ax <= EXPM1_SERIES_MAX {
        return expm1_series(xp::from(x)).hi;
    }
    let (v, m) = reduced(x);
    if x > fifty {
        return scale_round(v, m); // the 1 is below 2^-72 of the result
    }
    // m in [-73, 73]: scaling the pair is exact; |result| >= 0.005 keeps the
    // relative error of the subtraction tiny.
    xp::sub(xp::scale(v, F80::pow2(m)), xp::from(F80::ONE)).hi
}

pub fn expm1(x: f64) -> f64 {
    expm1l(F80::from(x)).to_f64()
}

pub fn expm1f(x: f32) -> f32 {
    expm1l(F80::from(x)).to_f32()
}
