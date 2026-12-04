//! Mathematical functions (D-016, D-018).
//!
//! The functions carry their C names. A name without a suffix takes and returns `f64`,
//! an `f` suffix means `f32` and an `l` suffix means [`F80`], the x87 80-bit extended
//! format (C's `long double` on x86_64).
//!
//! - **Exact `f64` functions** (D-016): [`fabs`], [`copysign`], [`floor`], [`ceil`],
//!   [`trunc`], [`round`] (halfway cases away from zero), [`fmod`], [`sqrt`], [`fmin`],
//!   [`fmax`]. Each has one exact result and returns it (`sqrt` is correctly rounded
//!   by the hardware). They have no `f32` or `F80` variants.
//! - **Exact helpers** in all three types (D-018): `frexp`, `ldexp`, `scalbn`, `modf`.
//!   The radix is 2, so `ldexp` and `scalbn` are the same function. Where C returns a
//!   second result through a pointer these return a pair: `frexp` gives `(fraction,
//!   exponent)` and `modf` gives `(fraction, integral part)`.
//! - **Transcendental functions** in all three types, each with an error below 1 ulp
//!   for every argument (D-018): `exp`, `exp2`, `expm1`, `log`, `log2`, `log10`,
//!   `log1p`, `pow`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sinh`,
//!   `cosh`, `tanh`, `hypot`, `cbrt`.
//! - **Classification** for all three types: [`fpclassify`], [`isnan`], [`isinf`],
//!   [`isfinite`], [`isnormal`], [`signbit`].
//!
//! Errors are reported through the return value only (NaN for a domain error, an
//! infinity for a pole or an overflow); special values follow C17 Annex F. Nothing
//! here can fail, allocate or panic.
//!
//! Every transcendental function is computed once, in pairs of extended numbers
//! ([`xpair`], about 128 significant bits), with table-driven argument reduction and
//! Taylor series whose coefficients are exact rationals. The `F80` result is the
//! pair's rounded sum; `f64` and `f32` round that once more. The tables are in
//! `consts.rs`, which `sloplibc/gen/gen-math-consts.py` generates from the
//! mathematical definitions (`make math-consts-check` compares the two).

mod atrig;
mod basic;
mod classify;
mod consts;
mod exp;
pub mod f80;
mod hyp;
mod log;
mod pow;
mod root;
mod round;
mod scale;
mod trig;
pub mod xpair;

pub use atrig::{acos, acosf, acosl, asin, asinf, asinl, atan, atan2, atan2f, atan2l, atanf, atanl};
pub use basic::{ceil, copysign, fabs, floor, fmax, fmin, fmod, round, sqrt, trunc};
pub use classify::{fpclassify, isfinite, isinf, isnan, isnormal, signbit, Classify};
pub use exp::{exp, exp2, exp2f, exp2l, expf, expl, expm1, expm1f, expm1l};
pub use f80::F80;
pub use hyp::{cosh, coshf, coshl, sinh, sinhf, sinhl, tanh, tanhf, tanhl};
pub use log::{
    log, log10, log10f, log10l, log1p, log1pf, log1pl, log2, log2f, log2l, logf, logl,
};
pub use pow::{pow, powf, powl};
pub use root::{cbrt, cbrtf, cbrtl, hypot, hypotf, hypotl};
pub use scale::{
    frexp, frexpf, frexpl, ldexp, ldexpf, ldexpl, modf, modff, modfl, scalbn, scalbnf, scalbnl,
};
pub use trig::{cos, cosf, cosl, sin, sinf, sinl, tan, tanf, tanl};
