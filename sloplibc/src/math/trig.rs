//! sin, cos, tan in `f32`, `f64` and [`F80`] (C17 7.12.4.5-7.12.4.7, Annex F
//! F.10.1.5-F.10.1.7; D-018).
//!
//! Argument reduction (Payne & Hanek, 1983): for |x| >= pi/4, x = M * 2^E with a
//! 64-bit integer M. Only the digits of 2/pi near position E matter for x * 2/pi mod 4:
//! earlier digits contribute multiples of 4, later ones less than the precision kept.
//! M is multiplied exactly, in 64-bit limbs, by a 384-bit window of 2/pi's binary
//! digits starting at bit E - 1; the integer part mod 4 is the quadrant q and the
//! fraction f (taken in [-1/2, 1/2)) gives r = f * pi/2. At least 382 fraction bits are
//! formed, so f keeps 128 correct bits even when about 190 leading bits cancel (x very
//! close to a multiple of pi/2). 64-bit integers and 32-bit partial products only: no
//! 128-bit arithmetic (D-015).
//!
//! Core: with t = j/64 the nearest table point to r and d = r - t (|d| <= 1/128 +
//! tiny),
//!     sin r = sin t cos d + cos t sin d,   cos r = cos t cos d - sin t sin d,
//! where sin d and cos d are Taylor series up to d^15 and d^16 (the first omitted term
//! is below 2^-150). tan is sin/cos in extended pairs.

use super::consts::{COS_TAB, INV_FACT, PI_2, PI_4, SIN_TAB, TWO_OVER_PI};
use super::f80::{BIAS, F80};
use super::round::nearest;
use super::xpair::{self as xp, Xpair};

/// 384-bit window of 2/pi.
const WIN_LIMBS: usize = 6;
const PROD_LIMBS: usize = WIN_LIMBS + 1;
/// d, d^3, ..., d^15
const SIN_TERMS: usize = 8;
/// 1, d^2, ..., d^16
const COS_TERMS: usize = 9;

const SIXTY_FOUR: F80 = F80::from_i64(64);

/// a * b = hi * 2^64 + lo, from 32-bit halves; returns `(hi, lo)`.
fn mul64(a: u64, b: u64) -> (u64, u64) {
    const LOW: u64 = 0xffff_ffff;
    let (a0, a1) = (a & LOW, a >> 32);
    let (b0, b1) = (b & LOW, b >> 32);
    // Each partial product is below 2^64, and so are the two sums: mid is below
    // 3 * 2^32 and hi is the true high word.
    let (p00, p01, p10, p11) = (a0 * b0, a0 * b1, a1 * b0, a1 * b1);
    let mid = (p00 >> 32) + (p01 & LOW) + (p10 & LOW);

    (p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32), (p00 & LOW) | (mid << 32))
}

/// 64 bits of 2/pi starting at digit i >= 1 (1 = first digit after the binary point).
fn two_over_pi_bits(i: i32) -> u64 {
    let idx = ((i - 1) / 64) as usize;
    let off = (i - 1) % 64;
    let mut v = TWO_OVER_PI[idx] << off;

    if off != 0 {
        v |= TWO_OVER_PI[idx + 1] >> (64 - off);
    }
    v
}

/// True if bit `b` of the little-endian number p is set; bits below 0 or above the
/// top read as zero.
fn bit(p: &[u64; PROD_LIMBS], b: i32) -> bool {
    b >= 0 && b < 64 * PROD_LIMBS as i32 && (p[(b / 64) as usize] >> (b % 64)) & 1 != 0
}

/// 64 bits of the little-endian number p starting at bit pos (bit 0 = LSB).
fn bits_at(p: &[u64; PROD_LIMBS], pos: i32) -> u64 {
    let mut v = 0;

    for k in 0..64 {
        if bit(p, pos + k) {
            v |= 1u64 << k;
        }
    }
    v
}

/// The highest set bit below bit `limit` of p, or -1.
fn top_bit(p: &[u64; PROD_LIMBS], limit: i32) -> i32 {
    let mut b = limit - 1;

    while b >= 0 {
        if bit(p, b) {
            return b;
        }
        b -= 1;
    }
    -1
}

/// A 64-bit integer v times 2^e as an exact number (v != 0, result normal).
fn scaled_u64(v: u64, e: i32) -> F80 {
    let z = v.leading_zeros();

    F80::from_bits(v << z, (e + 63 - z as i32 + BIAS) as u16)
}

/// x * 2/pi = q (mod 4) + f with f in [-1/2, 1/2); returns `(q, f * pi/2)`.
/// ax >= pi/4 and finite.
fn reduce(ax: F80) -> (i32, Xpair) {
    let mant = ax.mant();
    let e2 = ax.exp_field() as i32 - BIAS - 63; // ax = mant * 2^e2
    let s = if e2 - 1 > 1 { e2 - 1 } else { 1 };
    let mut win = [0u64; WIN_LIMBS];
    let mut prod = [0u64; PROD_LIMBS];

    for (k, limb) in win.iter_mut().rev().enumerate() {
        *limb = two_over_pi_bits(s + 64 * k as i32);
    }
    for k in 0..WIN_LIMBS {
        let (hi, lo) = mul64(mant, win[k]);
        let (sum, carry) = prod[k].overflowing_add(lo);
        prod[k] = sum;
        let hi = hi + carry as u64; // hi <= 2^64 - 2: cannot wrap
        let (sum, mut carry) = prod[k + 1].overflowing_add(hi);
        prod[k + 1] = sum;
        let mut i = k + 2;
        while carry && i < PROD_LIMBS {
            (prod[i], carry) = prod[i].overflowing_add(1);
            i += 1;
        }
    }
    // The window's last digit is worth 2^(e2 - (s + 383)), so the product has
    // s + 383 - e2 fraction bits.
    let frac_bits = s + 64 * WIN_LIMBS as i32 - 1 - e2;
    let mut q = (bits_at(&prod, frac_bits) & 3) as i32;
    let mut neg = false;
    if bit(&prod, frac_bits - 1) {
        // f >= 1/2: use f - 1 (two's complement of the fraction) and the next q.
        let mut borrow = 0;

        for limb in prod.iter_mut() {
            let v = *limb;

            *limb = 0u64.wrapping_sub(v).wrapping_sub(borrow);
            borrow = (v != 0 || borrow != 0) as u64;
        }
        q = (q + 1) & 3;
        neg = true;
    }
    // Clear the integer part; prod now holds |f| * 2^frac_bits.
    for (k, limb) in prod.iter_mut().enumerate() {
        let lo_bit = 64 * k as i32;

        if lo_bit >= frac_bits {
            *limb = 0;
        } else if lo_bit + 64 > frac_bits {
            *limb &= (1u64 << (frac_bits - lo_bit)) - 1;
        }
    }
    let t = top_bit(&prod, frac_bits);
    if t < 0 {
        // f == 0: x is a multiple of pi/2 (cannot happen for x != 0)
        return (q, xp::from(F80::ZERO));
    }
    let fhi = scaled_u64(bits_at(&prod, t - 63), t - 63 - frac_bits);
    let lo64 = bits_at(&prod, t - 127);
    let flo = if lo64 != 0 { scaled_u64(lo64, t - 127 - frac_bits) } else { F80::ZERO };
    let r = xp::mul(xp::fast_two_sum(fhi, flo), PI_2);
    (q, if neg { xp::neg(r) } else { r })
}

/// (-1)^k / n! as a pair.
fn signed_inv_fact(n: usize, k: usize) -> Xpair {
    if k & 1 != 0 {
        xp::neg(INV_FACT[n])
    } else {
        INV_FACT[n]
    }
}

/// `(sin r, cos r)` for a pair |r| <= pi/4 + tiny.
fn sincos_core(r: Xpair) -> (Xpair, Xpair) {
    let j = nearest(r.hi * SIXTY_FOUR); // -50 .. 50
    let aj = j.unsigned_abs() as usize;
    let d = xp::sub(r, xp::from(F80::from(j) / SIXTY_FOUR));
    let d2 = xp::mul(d, d);
    let mut sd = signed_inv_fact(2 * SIN_TERMS - 1, SIN_TERMS - 1);
    let mut cd = signed_inv_fact(2 * COS_TERMS - 2, COS_TERMS - 1);
    let mut st = SIN_TAB[aj];
    let ct = COS_TAB[aj];

    for k in (0..SIN_TERMS - 1).rev() {
        sd = xp::add(xp::mul(sd, d2), signed_inv_fact(2 * k + 1, k));
    }
    sd = xp::mul(sd, d);
    for k in (0..COS_TERMS - 1).rev() {
        cd = xp::add(xp::mul(cd, d2), signed_inv_fact(2 * k, k));
    }
    if j < 0 {
        st = xp::neg(st);
    }
    (
        xp::add(xp::mul(st, cd), xp::mul(ct, sd)),
        xp::sub(xp::mul(ct, cd), xp::mul(st, sd)),
    )
}

#[derive(Clone, Copy, PartialEq)]
enum Function {
    Sin,
    Cos,
    Tan,
}

fn trig(x: F80, function: Function) -> F80 {
    let ax = if x < F80::ZERO { -x } else { x };
    let neg = x < F80::ZERO;

    if x.is_nan() {
        return x + x;
    }
    if ax == F80::INFINITY {
        return F80::NAN; // domain error
    }
    if ax < F80::pow2(-70) {
        // sin x, tan x round to x; cos x to 1
        return if function == Function::Cos { F80::ONE } else { x };
    }
    let (q, r) = if ax <= PI_4 { (0, xp::from(ax)) } else { reduce(ax) };
    let (s, c) = sincos_core(r);
    match function {
        Function::Sin => {
            let mut v = if q & 1 != 0 { c } else { s };
            if q >= 2 {
                v = xp::neg(v);
            }
            (if neg { xp::neg(v) } else { v }).hi // sin is odd
        }
        Function::Cos => {
            let mut v = if q & 1 != 0 { s } else { c };
            if q == 1 || q == 2 {
                v = xp::neg(v);
            }
            v.hi // cos is even
        }
        Function::Tan => {
            let v = if q & 1 != 0 { xp::neg(xp::div(c, s)) } else { xp::div(s, c) };
            (if neg { xp::neg(v) } else { v }).hi // tan is odd
        }
    }
}

pub fn sinl(x: F80) -> F80 {
    trig(x, Function::Sin)
}

pub fn cosl(x: F80) -> F80 {
    trig(x, Function::Cos)
}

pub fn tanl(x: F80) -> F80 {
    trig(x, Function::Tan)
}

pub fn sin(x: f64) -> f64 {
    sinl(F80::from(x)).to_f64()
}

pub fn cos(x: f64) -> f64 {
    cosl(F80::from(x)).to_f64()
}

pub fn tan(x: f64) -> f64 {
    tanl(F80::from(x)).to_f64()
}

pub fn sinf(x: f32) -> f32 {
    sinl(F80::from(x)).to_f32()
}

pub fn cosf(x: f32) -> f32 {
    cosl(F80::from(x)).to_f32()
}

pub fn tanf(x: f32) -> f32 {
    tanl(F80::from(x)).to_f32()
}
