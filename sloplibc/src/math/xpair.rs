//! Extended pairs (D-018): a value is the unevaluated sum `hi + lo` of two [`F80`]s
//! with |lo| <= ulp(hi)/2, about 128 significant bits. The transcendental cores
//! compute in this format so that the extended result, and the `f64` and `f32` results
//! derived from it, have errors far below 1 ulp.
//!
//! Requirements: the x87 control word selects 64-bit precision and round-to-nearest
//! (Linux's initial state; libc-test checks it), and every operation is evaluated
//! exactly as written, one rounding each (the x87 has no FMA, and [`F80`] performs one
//! instruction per operator). Operands must stay well inside the exponent range:
//! Veltkamp splitting multiplies by 2^32 + 1, so |a| must be below 2^16350; the cores
//! only use reduced arguments.
//!
//! Algorithms: TwoSum (Knuth, TAOCP vol. 2, 4.2.2, Theorem B), Fast2Sum (Dekker 1971,
//! valid when |a| >= |b| or a == 0), Veltkamp splitting and Dekker's exact product.
//!
//! The module is public so that the test suite can check the arithmetic the maths
//! functions rest on.

use super::f80::F80;

/// The unevaluated sum `hi + lo`.
#[derive(Clone, Copy, Debug)]
pub struct Xpair {
    pub hi: F80,
    pub lo: F80,
}

/// 2^32 + 1, the Veltkamp splitting constant for a 64-bit significand.
const SPLITTER: F80 = F80::from_i64(4_294_967_297);
const TWO: F80 = F80::from_i64(2);

/// a + b = hi + lo exactly, for any a, b.
#[inline]
pub fn two_sum(a: F80, b: F80) -> Xpair {
    let hi = a + b;
    let bb = hi - a;
    let lo = (a - (hi - bb)) + (b - bb);
    Xpair { hi, lo }
}

/// a + b = hi + lo exactly, when |a| >= |b| (or a is zero).
#[inline]
pub fn fast_two_sum(a: F80, b: F80) -> Xpair {
    let hi = a + b;
    let lo = b - (hi - a);
    Xpair { hi, lo }
}

/// a = hi + lo, each with at most 32 significant bits.
#[inline]
pub fn split(a: F80) -> (F80, F80) {
    let c = SPLITTER * a;
    let hi = c - (c - a);
    let lo = a - hi;
    (hi, lo)
}

/// a * b = hi + lo exactly (no overflow or underflow assumed).
#[inline]
pub fn two_prod(a: F80, b: F80) -> Xpair {
    let hi = a * b;
    let (ah, al) = split(a);
    let (bh, bl) = split(b);
    let lo = ((ah * bh - hi) + ah * bl + al * bh) + al * bl;
    Xpair { hi, lo }
}

/// The pair with value `a`.
#[inline]
pub const fn from(a: F80) -> Xpair {
    Xpair { hi: a, lo: F80::ZERO }
}

#[inline]
pub fn add(a: Xpair, b: Xpair) -> Xpair {
    let mut s = two_sum(a.hi, b.hi);
    let t = two_sum(a.lo, b.lo);

    s.lo += t.hi;
    s = fast_two_sum(s.hi, s.lo);
    s.lo += t.lo;
    fast_two_sum(s.hi, s.lo)
}

#[inline]
pub fn neg(a: Xpair) -> Xpair {
    Xpair { hi: -a.hi, lo: -a.lo }
}

#[inline]
pub fn sub(a: Xpair, b: Xpair) -> Xpair {
    add(a, neg(b))
}

#[inline]
pub fn mul(a: Xpair, b: Xpair) -> Xpair {
    let mut p = two_prod(a.hi, b.hi);

    p.lo += a.hi * b.lo + a.lo * b.hi;
    fast_two_sum(p.hi, p.lo)
}

/// A pair times a single number.
#[inline]
pub fn mul_ld(a: Xpair, b: F80) -> Xpair {
    let mut p = two_prod(a.hi, b);

    p.lo += a.lo * b;
    fast_two_sum(p.hi, p.lo)
}

/// a / b by long division: three partial quotients, each correcting the remainder.
#[inline]
pub fn div(a: Xpair, b: Xpair) -> Xpair {
    let q1 = a.hi / b.hi;
    let mut r = sub(a, mul_ld(b, q1));
    let q2 = r.hi / b.hi;

    r = sub(r, mul_ld(b, q2));
    let q3 = r.hi / b.hi;
    let q = fast_two_sum(q1, q2);
    add(q, from(q3))
}

/// sqrt(a) for a pair a >= 0: one Newton correction on the x87 square root.
#[inline]
pub fn sqrt(a: Xpair) -> Xpair {
    let s = a.hi.sqrt();

    if s == F80::ZERO {
        return from(F80::ZERO);
    }
    let sq = two_prod(s, s);
    let rem = ((a.hi - sq.hi) - sq.lo) + a.lo;
    fast_two_sum(s, rem / (TWO * s))
}

/// Exact scaling by a power of two that keeps the pair in the normal range.
#[inline]
pub fn scale(a: Xpair, pow2: F80) -> Xpair {
    Xpair { hi: a.hi * pow2, lo: a.lo * pow2 }
}
