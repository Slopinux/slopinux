//! sinh, cosh, tanh in `f32`, `f64` and [`F80`] (C17 7.12.5.4-7.12.5.6, Annex F
//! F.10.2.4-F.10.2.6; D-018).
//!
//! With E = e^|x| - 1 as an extended pair (no cancellation near 0):
//!     sinh|x| = (E + E/(E + 1)) / 2,   tanh|x| = E2 / (E2 + 2) with E2 = e^(2|x|) - 1,
//!     cosh x = (a + 1/a) / 2 with a = e^|x|.
//! Beyond |x| = 40, e^-|x| is below 2^-115 of the result: sinh and cosh are e^|x| / 2,
//! rounded once by [`scale_round`] (so the overflow edge is exact). Beyond |x| = 25,
//! tanh rounds to +-1 (1 - 2e^-50 is within 2^-71 of 1).

use super::consts::EXPM1_SERIES_MAX;
use super::exp::{expm1_series, reduced};
use super::f80::F80;
use super::round::scale_round;
use super::xpair::{self as xp, Xpair};

const HALF: F80 = F80::pow2(-1);
const TWO: F80 = F80::from_i64(2);
/// Above this e^|x| / 2 overflows.
const OVERFLOW: F80 = F80::from_i64(11400);
/// Above this e^-|x| no longer affects sinh and cosh.
const LARGE: F80 = F80::from_i64(40);

/// e^x - 1 as a pair for 0 <= x <= 50.
fn expm1_pair(x: F80) -> Xpair {
    if x <= EXPM1_SERIES_MAX {
        return expm1_series(xp::from(x));
    }
    let (v, m) = reduced(x); // m in [0, 73]: exact scaling
    xp::sub(xp::scale(v, F80::pow2(m)), xp::from(F80::ONE))
}

/// e^ax / 2 rounded once, for 40 < ax <= 11400.
fn half_exp(ax: F80) -> F80 {
    let (v, m) = reduced(ax);

    scale_round(v, m - 1)
}

pub fn sinhl(x: F80) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };

    if x.is_nan() {
        return x + x;
    }
    if ax < F80::pow2(-70) || ax == F80::INFINITY {
        return x; // keeps -0 and +-inf
    }
    let r = if ax > OVERFLOW {
        F80::INFINITY
    } else if ax > LARGE {
        half_exp(ax)
    } else {
        let e = expm1_pair(ax);
        xp::scale(xp::add(e, xp::div(e, xp::add(e, xp::from(F80::ONE)))), HALF).hi
    };
    if x < F80::ZERO {
        -r
    } else {
        r
    }
}

pub fn coshl(x: F80) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };

    if x.is_nan() {
        return x + x;
    }
    if ax == F80::INFINITY {
        return ax;
    }
    if ax < F80::pow2(-70) {
        return F80::ONE;
    }
    if ax > OVERFLOW {
        return F80::INFINITY;
    }
    if ax > LARGE {
        return half_exp(ax);
    }
    let (a, m) = reduced(ax);
    let a = xp::scale(a, F80::pow2(m)); // m in [0, 58]: exact
    xp::scale(xp::add(a, xp::div(xp::from(F80::ONE), a)), HALF).hi
}

pub fn tanhl(x: F80) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };

    if x.is_nan() {
        return x + x;
    }
    if ax < F80::pow2(-70) {
        return x; // keeps -0
    }
    let r = if ax > F80::from_i64(25) {
        F80::ONE // including +-inf
    } else {
        let e = expm1_pair(TWO * ax);
        xp::div(e, xp::add(e, xp::from(TWO))).hi
    };
    if x < F80::ZERO {
        -r
    } else {
        r
    }
}

pub fn sinh(x: f64) -> f64 {
    sinhl(F80::from(x)).to_f64()
}

pub fn sinhf(x: f32) -> f32 {
    sinhl(F80::from(x)).to_f32()
}

pub fn cosh(x: f64) -> f64 {
    coshl(F80::from(x)).to_f64()
}

pub fn coshf(x: f32) -> f32 {
    coshl(F80::from(x)).to_f32()
}

pub fn tanh(x: f64) -> f64 {
    tanhl(F80::from(x)).to_f64()
}

pub fn tanhf(x: f32) -> f32 {
    tanhl(F80::from(x)).to_f32()
}
