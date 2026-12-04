//! pow in `f32`, `f64` and [`F80`] (C17 7.12.7.4, Annex F F.10.4.4; D-018).
//!
//! Special cases follow F.10.4.4 exactly (see [`powl`]). Otherwise, for finite x != 0:
//!     |x|^y = e^z,  z = y * log|x|,
//! with log|x| as an extended pair (about 2^-114 absolute) and z formed exactly from it
//! (Dekker product), so z's absolute error stays near |z| * 2^-110 and e^z (through
//! the pair-argument exp core) is far below 1 ulp for every |z| that does not overflow
//! or underflow. A negative x needs an integer y; an odd y gives a negative result.
//! Results that are exactly representable (pow(2, 10), pow(9, 0.5), pow(x, 1)) come out
//! exact, because the pair is much closer to them than half an ulp.

use super::exp::reduced_pair;
use super::f80::{BIAS, F80};
use super::log::log_pair;
use super::round::scale_round;
use super::xpair as xp;

#[derive(Clone, Copy, PartialEq)]
enum IntKind {
    NotInteger,
    Odd,
    Even,
}

/// Integer classification of a finite y from its bits.
fn int_kind(y: F80) -> IntKind {
    let e = y.exp_field() as i32 - BIAS;

    if y == F80::ZERO {
        return IntKind::Even;
    }
    if e < 0 {
        return IntKind::NotInteger;
    }
    if e >= 64 {
        return IntKind::Even; // the lowest significand bit is worth 2 or more
    }
    let frac_bits = 63 - e; // significand bits below the units bit, 0 .. 63
    if frac_bits > 0 && y.mant() & ((1u64 << frac_bits) - 1) != 0 {
        return IntKind::NotInteger;
    }
    if (y.mant() >> frac_bits) & 1 != 0 {
        IntKind::Odd
    } else {
        IntKind::Even
    }
}

pub fn powl(x: F80, y: F80) -> F80 {
    let inf = F80::INFINITY;
    let ax = x.abs();

    if y == F80::ZERO {
        return F80::ONE; // pow(x, +-0) = 1, even for a NaN x
    }
    if x == F80::ONE {
        return F80::ONE; // pow(+1, y) = 1, even for a NaN y
    }
    if x.is_nan() || y.is_nan() {
        return x + y;
    }
    if y.abs() == inf {
        if ax == F80::ONE {
            return F80::ONE; // pow(-1, +-inf) = 1
        }
        return if (ax < F80::ONE) == (y < F80::ZERO) { inf } else { F80::ZERO };
    }
    let kind = int_kind(y);
    if x == F80::ZERO {
        if y < F80::ZERO {
            // pole: +-inf for odd y, else +inf
            return if kind == IntKind::Odd && x.signbit() { -inf } else { inf };
        }
        return if kind == IntKind::Odd { x } else { F80::ZERO };
    }
    if ax == inf {
        if x > F80::ZERO {
            return if y < F80::ZERO { F80::ZERO } else { inf };
        }
        if y < F80::ZERO {
            return if kind == IntKind::Odd { F80::NEG_ZERO } else { F80::ZERO };
        }
        return if kind == IntKind::Odd { -inf } else { inf };
    }
    if x < F80::ZERO && kind == IntKind::NotInteger {
        return F80::NAN; // domain error
    }
    let neg = x < F80::ZERO && kind == IntKind::Odd;

    // x = -1 (x = +1 returned above): every |y| > 2^64 is an even integer, and finite
    // integer y give +-1 exactly; the shortcut below must not see |x| == 1.
    if ax == F80::ONE {
        return if neg { -F80::ONE } else { F80::ONE };
    }
    // |y| > 2^16000 with |x| != 1: |y log|x|| is far beyond the range either way (and
    // would overflow the Veltkamp split below).
    let r = if y.abs() > F80::pow2(16000) {
        if (ax > F80::ONE) == (y > F80::ZERO) {
            inf
        } else {
            F80::ZERO
        }
    } else {
        let z = xp::mul_ld(log_pair(ax), y);
        if z.hi > F80::from_i64(11357) {
            inf
        } else if z.hi < F80::from_i64(-11500) {
            F80::ZERO
        } else {
            let (v, m) = reduced_pair(z);
            scale_round(v, m)
        }
    };
    if neg {
        -r
    } else {
        r
    }
}

pub fn pow(x: f64, y: f64) -> f64 {
    powl(F80::from(x), F80::from(y)).to_f64()
}

pub fn powf(x: f32, y: f32) -> f32 {
    powl(F80::from(x), F80::from(y)).to_f32()
}
