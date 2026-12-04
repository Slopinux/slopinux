//! Classification of floating-point values (C17 7.12.3): `fpclassify`, `isnan`,
//! `isinf`, `isfinite`, `isnormal` and `signbit` for `f32`, `f64` and [`F80`].
//!
//! All of them look at the bit pattern only, so none can raise a floating-point
//! exception, not even for a signaling NaN. The categories are `core`'s
//! [`FpCategory`] (C's `FP_NAN`, `FP_INFINITE`, `FP_ZERO`, `FP_SUBNORMAL`,
//! `FP_NORMAL`).

use core::num::FpCategory;

use super::f80::{EXP_MAX, F80, INT_BIT};

/// A type the classification functions accept.
pub trait Classify: Copy {
    fn fpclassify(self) -> FpCategory;
    /// True if the sign bit is set, also for zeros and NaNs.
    fn signbit(self) -> bool;
}

/// The category of an IEEE 754 interchange format from its exponent field and
/// fraction; `exp_max` is the all-ones exponent.
fn ieee_category(exp: u64, exp_max: u64, frac: u64) -> FpCategory {
    if exp == exp_max {
        if frac == 0 {
            FpCategory::Infinite
        } else {
            FpCategory::Nan
        }
    } else if exp == 0 {
        if frac == 0 {
            FpCategory::Zero
        } else {
            FpCategory::Subnormal
        }
    } else {
        FpCategory::Normal
    }
}

impl Classify for f64 {
    fn fpclassify(self) -> FpCategory {
        let u = self.to_bits();

        ieee_category((u >> 52) & 0x7ff, 0x7ff, u & 0x000f_ffff_ffff_ffff)
    }

    fn signbit(self) -> bool {
        self.to_bits() >> 63 != 0
    }
}

impl Classify for f32 {
    fn fpclassify(self) -> FpCategory {
        let u = self.to_bits() as u64;

        ieee_category((u >> 23) & 0xff, 0xff, u & 0x007f_ffff)
    }

    fn signbit(self) -> bool {
        self.to_bits() >> 31 != 0
    }
}

impl Classify for F80 {
    /// The x87's own reading of the encoding: a non-zero exponent field with a clear
    /// integer bit is an invalid operand and counts as a NaN, and an exponent field of
    /// zero with the integer bit set (a "pseudo-denormal") is a subnormal operand.
    fn fpclassify(self) -> FpCategory {
        let e = self.exp_field();
        let mant = self.mant();

        if e == 0 {
            if mant == 0 {
                FpCategory::Zero
            } else {
                FpCategory::Subnormal
            }
        } else if mant & INT_BIT == 0 {
            FpCategory::Nan
        } else if e == EXP_MAX {
            if mant == INT_BIT {
                FpCategory::Infinite
            } else {
                FpCategory::Nan
            }
        } else {
            FpCategory::Normal
        }
    }

    fn signbit(self) -> bool {
        F80::signbit(self)
    }
}

pub fn fpclassify<T: Classify>(x: T) -> FpCategory {
    x.fpclassify()
}

pub fn isnan<T: Classify>(x: T) -> bool {
    x.fpclassify() == FpCategory::Nan
}

pub fn isinf<T: Classify>(x: T) -> bool {
    x.fpclassify() == FpCategory::Infinite
}

pub fn isfinite<T: Classify>(x: T) -> bool {
    !matches!(x.fpclassify(), FpCategory::Nan | FpCategory::Infinite)
}

pub fn isnormal<T: Classify>(x: T) -> bool {
    x.fpclassify() == FpCategory::Normal
}

pub fn signbit<T: Classify>(x: T) -> bool {
    x.signbit()
}
