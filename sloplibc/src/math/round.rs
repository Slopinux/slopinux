//! Rounding helpers shared by the cores (D-018).

use super::f80::F80;
use super::xpair::{self as xp, Xpair};

const HALF: F80 = F80::pow2(-1);
/// The smallest subnormal, 2^-16445.
const MIN_SUBNORMAL: F80 = F80::from_bits(1, 0);

/// Nearest integer of |v| < 2^62 (halfway cases away from zero).
pub(super) fn nearest(v: F80) -> i64 {
    (if v < F80::ZERO { v - HALF } else { v + HALF }).to_i64_trunc()
}

/// (v.hi + v.lo) * 2^m rounded once, for v.hi > 0 or < 0 with |v.hi| in [2^-4, 2^4]
/// and m in [-17000, 17000]: overflow gives infinity, the subnormal range is rounded
/// with lo taken into account.
pub(super) fn scale_round(v: Xpair, m: i32) -> F80 {
    if m > 16383 {
        // the first factor is exact or overflows to infinity
        return (v.hi * F80::pow2(16383)) * F80::pow2(m - 16383);
    }
    if m >= -16300 {
        // |result| >= 2^-16305: normal, the scaling is exact
        return v.hi * F80::pow2(m);
    }
    // Subnormal range. Move the pair down exactly to just above it (lo stays normal),
    // round hi once, then correct by one unit of the subnormal grid when the
    // remainder including lo passes half a unit.
    let v = xp::scale(v, F80::pow2(-16000));
    let ms = m + 16000; // in [-1000, -300]
    if ms < -1000 {
        // far below half the least subnormal
        return if v.hi < F80::ZERO { F80::NEG_ZERO } else { F80::ZERO };
    }
    let mut hs = v.hi * F80::pow2(ms); // rounds once
    let back = hs * F80::pow2(-ms); // exact
    let rem = (v.hi - back) + v.lo; // v.hi - back is exact (Sterbenz)
    let half = F80::pow2(-16446 - ms); // half a subnormal unit, scaled up
    if rem > half {
        hs += MIN_SUBNORMAL;
    } else if rem < -half {
        hs -= MIN_SUBNORMAL;
    }
    hs
}
