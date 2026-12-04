//! log, log2, log10, log1p in `f32`, `f64` and [`F80`] (C17 7.12.6.7-7.12.6.10,
//! Annex F F.10.3.7-F.10.3.10; D-018).
//!
//! Core: y = 2^e * m with m in [sqrt(1/2), sqrt(2)), so that y near 1 has e = 0 and no
//! cancellation. With c = j/64 the nearest table point to m (c = 1 when m is near 1,
//! where log c is exactly 0):
//!     log m = log c + log(m/c) = log c + 2 atanh(s),  s = (m - c)/(m + c),
//! |s| < 0.0056, and 2 atanh(s) = 2s (1 + s^2/3 + s^4/5 + ...), 11 terms (the first
//! omitted one is below 2^-160 relative). m - c is exact (Sterbenz); the rest is in
//! extended pairs. log2 and log10 scale log m by a pair 1/ln 2 or 1/ln 10 and add e or
//! e * log10(2), so exact cases (log2 of a power of two) come out exact.

use super::consts::{INV_LN10, INV_LN2, INV_ODD, LN2, LOG10_2, LOG_J_MIN, LOG_TAB, SQRT_2};
use super::f80::{BIAS, F80};
use super::round::nearest;
use super::xpair::{self as xp, Xpair};

const ATANH_TERMS: usize = 11;

const HALF: F80 = F80::pow2(-1);
const TWO: F80 = F80::from_i64(2);
const SIXTY_FOUR: F80 = F80::from_i64(64);

/// 2 atanh(s) = log((1 + s)/(1 - s)) for a pair |s| < 0.0056.
fn log_series(s: Xpair) -> Xpair {
    let t = xp::mul(s, s);
    let mut p = INV_ODD[ATANH_TERMS - 1];

    for n in (0..ATANH_TERMS - 1).rev() {
        p = xp::add(xp::mul(p, t), INV_ODD[n]);
    }
    xp::mul(xp::scale(s, TWO), p)
}

/// log(y) = e * ln 2 + result, returned as `(result, e)`, for a pair y with y.hi
/// positive, finite and normal.
fn log_parts(y: Xpair) -> (Xpair, i32) {
    let mut ex = y.hi.exp_field() as i32 - BIAS;

    // m.hi in [1, 2), exact. 2^-16383 is not a normal number, so the top binade is
    // scaled in two steps (pow2 takes -16382 .. 16383).
    let mut m = if ex > 16382 {
        xp::scale(xp::scale(y, F80::pow2(-16382)), F80::pow2(16382 - ex))
    } else {
        xp::scale(y, F80::pow2(-ex))
    };
    if m.hi >= SQRT_2 {
        m = xp::scale(m, HALF);
        ex += 1;
    }
    let j = nearest(m.hi * SIXTY_FOUR); // 45 .. 91
    let c = F80::from(j) / SIXTY_FOUR;
    let s = xp::div(xp::sub(m, xp::from(c)), xp::add(m, xp::from(c)));
    (xp::add(LOG_TAB[(j - LOG_J_MIN) as usize], log_series(s)), ex)
}

/// The result for arguments where it is fixed: NaN, negative, zero, +infinity.
fn log_special(x: F80) -> Option<F80> {
    if x.is_nan() {
        return Some(x + x);
    }
    if x < F80::ZERO {
        return Some(F80::NAN); // including -inf: domain error
    }
    if x == F80::ZERO {
        return Some(F80::NEG_INFINITY); // log(+-0) = -inf
    }
    if x == F80::INFINITY {
        return Some(x);
    }
    None
}

/// log(x) = e * ln 2 + result, returned as `(result, e)`, for finite x > 0, subnormals
/// included.
fn log_of(x: F80) -> (Xpair, i32) {
    let mut x = x;
    let mut extra = 0;

    // Subnormal: scale into the normal range. Testing the exponent field rather than
    // x < 2^-16382 also sends a pseudo-denormal through the multiplication, which
    // normalises it; log_parts needs a true exponent.
    if x.exp_field() == 0 {
        x *= F80::pow2(64);
        extra = -64;
    }
    let (l, e) = log_parts(xp::from(x));
    (l, e + extra)
}

/// log(x) as a pair, for finite x > 0 (subnormals included), to about 2^-114
/// absolute.
pub(super) fn log_pair(x: F80) -> Xpair {
    let (l, e) = log_of(x);

    xp::add(xp::mul_ld(LN2, F80::from(e)), l)
}

pub fn logl(x: F80) -> F80 {
    if let Some(r) = log_special(x) {
        return r;
    }
    log_pair(x).hi
}

pub fn log2l(x: F80) -> F80 {
    if let Some(r) = log_special(x) {
        return r;
    }
    let (l, e) = log_of(x);
    xp::add(xp::from(F80::from(e)), xp::mul(l, INV_LN2)).hi
}

pub fn log10l(x: F80) -> F80 {
    if let Some(r) = log_special(x) {
        return r;
    }
    let (l, e) = log_of(x);
    xp::add(xp::mul_ld(LOG10_2, F80::from(e)), xp::mul(l, INV_LN10)).hi
}

pub fn log1pl(x: F80) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };

    if x.is_nan() {
        return x + x;
    }
    if x == -F80::ONE {
        return F80::NEG_INFINITY;
    }
    if x < -F80::ONE {
        return F80::NAN; // including -inf
    }
    if x == F80::INFINITY {
        return x;
    }
    if ax <= F80::pow2(-70) {
        return x; // x - x^2/2 rounds to x; keeps -0
    }
    if ax <= F80::pow2(-7) {
        // log(1 + x) = 2 atanh(x / (2 + x))
        return log_series(xp::div(xp::from(x), xp::two_sum(TWO, x))).hi;
    }
    let (l, e) = log_parts(xp::two_sum(F80::ONE, x)); // 1 + x exactly, as a pair
    xp::add(xp::mul_ld(LN2, F80::from(e)), l).hi
}

pub fn log(x: f64) -> f64 {
    logl(F80::from(x)).to_f64()
}

pub fn logf(x: f32) -> f32 {
    logl(F80::from(x)).to_f32()
}

pub fn log2(x: f64) -> f64 {
    log2l(F80::from(x)).to_f64()
}

pub fn log2f(x: f32) -> f32 {
    log2l(F80::from(x)).to_f32()
}

pub fn log10(x: f64) -> f64 {
    log10l(F80::from(x)).to_f64()
}

pub fn log10f(x: f32) -> f32 {
    log10l(F80::from(x)).to_f32()
}

pub fn log1p(x: f64) -> f64 {
    log1pl(F80::from(x)).to_f64()
}

pub fn log1pf(x: f32) -> f32 {
    log1pl(F80::from(x)).to_f32()
}
