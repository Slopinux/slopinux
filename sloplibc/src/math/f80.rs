//! `F80`: the x87 80-bit extended-precision number (C's `long double` on x86_64).
//!
//! Layout (x86_64 SysV ABI): a 64-bit significand with an explicit integer bit
//! (bit 63), then 16 bits holding the sign (bit 15) and a 15-bit exponent biased by
//! 16383. The object is 16 bytes; bytes 10..15 are padding and always zero here.
//!
//! Rust has no such type, so the arithmetic is done by the x87 itself: every operation
//! loads its operands from memory, executes one x87 instruction and stores the result
//! (`fstp tbyte ptr` stores all 80 bits, so nothing is rounded twice). The maths
//! functions rely on each operation being rounded once to a 64-bit significand, which
//! is what the x87 does under the control word Linux gives a new process: precision
//! control 64-bit, round to nearest, every exception masked (the SysV ABI's initial
//! state; libc-test checks it). No operation here changes the control word, except the
//! truncating conversion to an integer, which restores it before it returns.
//!
//! Every assembly block leaves the x87 register stack empty and declares all eight
//! registers clobbered; in exchange the compiler guarantees that the stack is empty on
//! entry, so the pushes below cannot overflow it.
//!
//! Encodings with a non-zero exponent field and a clear integer bit ("unnormals",
//! "pseudo-infinities", "pseudo-NaNs") are invalid operands to the x87: arithmetic on
//! them gives the default NaN and they compare unordered, so the functions built on
//! this type treat them as NaN.

use core::arch::asm;
use core::cmp::Ordering;
use core::fmt;
use core::ops::{Add, AddAssign, Div, Mul, MulAssign, Neg, Sub, SubAssign};

/// The exponent bias.
pub const BIAS: i32 = 16383;
/// The exponent field of infinities and NaNs.
pub const EXP_MAX: u16 = 0x7fff;
/// The explicit integer bit of the significand.
pub const INT_BIT: u64 = 0x8000_0000_0000_0000;
/// The sign bit in the sign-and-exponent word.
pub const SIGN: u16 = 0x8000;

/// An x87 80-bit extended-precision number.
#[repr(C, align(16))]
#[derive(Clone, Copy)]
pub struct F80 {
    mant: u64,
    se: u16,
    pad: [u16; 3],
}

/// Runs x87 instructions. Appends the clobber list that every block needs: all eight
/// x87 registers (which also tells the compiler to hand over an empty stack).
macro_rules! x87 {
    ($($body:tt)*) => {
        asm!(
            $($body)*
            out("st(0)") _, out("st(1)") _, out("st(2)") _, out("st(3)") _,
            out("st(4)") _, out("st(5)") _, out("st(6)") _, out("st(7)") _,
            options(nostack),
        )
    };
}

impl F80 {
    pub const ZERO: F80 = F80::from_bits(0, 0);
    pub const NEG_ZERO: F80 = F80::from_bits(0, SIGN);
    pub const ONE: F80 = F80::from_i64(1);
    pub const INFINITY: F80 = F80::from_bits(INT_BIT, EXP_MAX);
    pub const NEG_INFINITY: F80 = F80::from_bits(INT_BIT, SIGN | EXP_MAX);
    /// A quiet NaN (positive, empty payload).
    pub const NAN: F80 = F80::from_bits(0xc000_0000_0000_0000, EXP_MAX);

    /// The number with this significand and sign-and-exponent word.
    pub const fn from_bits(mant: u64, se: u16) -> F80 {
        F80 { mant, se, pad: [0; 3] }
    }

    /// The significand, including the explicit integer bit.
    pub const fn mant(self) -> u64 {
        self.mant
    }

    /// The sign-and-exponent word: `sign << 15 | biased exponent`.
    pub const fn se(self) -> u16 {
        self.se
    }

    /// The biased exponent field (0 for zeros and subnormals, 0x7fff for inf/NaN).
    pub const fn exp_field(self) -> u16 {
        self.se & EXP_MAX
    }

    /// True if the sign bit is set (also for -0 and negative NaNs).
    pub const fn signbit(self) -> bool {
        self.se & SIGN != 0
    }

    /// |x| by clearing the sign bit: unlike `if x < 0 { -x } else { x }`, it also
    /// turns -0 into +0.
    pub const fn abs(self) -> F80 {
        F80::from_bits(self.mant, self.se & EXP_MAX)
    }

    /// 2^n for n in [-16382, 16383], exactly. Callers must keep n in that range:
    /// outside it the bit pattern is a different number (n = -16383 encodes a
    /// pseudo-denormal worth 2^-16382), with no error. Split larger scalings into two
    /// steps.
    pub const fn pow2(n: i32) -> F80 {
        F80::from_bits(INT_BIT, n.wrapping_add(BIAS) as u16)
    }

    /// The integer `v`, exactly (every 64-bit integer fits the 64-bit significand).
    pub const fn from_u64(v: u64) -> F80 {
        if v == 0 {
            return F80::ZERO;
        }
        let shift = v.leading_zeros();
        F80::from_bits(v << shift, (BIAS as u32 + 63 - shift) as u16)
    }

    /// The integer `v`, exactly.
    pub const fn from_i64(v: i64) -> F80 {
        let magnitude = F80::from_u64(v.unsigned_abs());
        if v < 0 {
            F80::from_bits(magnitude.mant, magnitude.se | SIGN)
        } else {
            magnitude
        }
    }

    /// `x` widened, exactly. A signaling NaN becomes quiet, as in any x87 load of a
    /// narrower format.
    #[inline]
    pub fn from_f64(x: f64) -> F80 {
        let mut r = F80::ZERO;
        // SAFETY: reads the 8 bytes of `x` and writes the 10 value bytes of `r`, both
        // live locals; the x87 stack is balanced (one push, one pop).
        unsafe {
            x87!(
                "fld qword ptr [{x}]",
                "fstp tbyte ptr [{r}]",
                x = in(reg) &x,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// `x` widened, exactly (see [`F80::from_f64`]).
    #[inline]
    pub fn from_f32(x: f32) -> F80 {
        let mut r = F80::ZERO;
        // SAFETY: reads the 4 bytes of `x` and writes the 10 value bytes of `r`, both
        // live locals; the x87 stack is balanced.
        unsafe {
            x87!(
                "fld dword ptr [{x}]",
                "fstp tbyte ptr [{r}]",
                x = in(reg) &x,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// The nearest `f64` (ties to even; overflow gives infinity, the subnormal range
    /// is rounded once).
    #[inline]
    pub fn to_f64(self) -> f64 {
        let mut r = 0.0f64;
        // SAFETY: reads the 10 value bytes of `self` and writes the 8 bytes of `r`,
        // both live locals; the x87 stack is balanced.
        unsafe {
            x87!(
                "fld tbyte ptr [{a}]",
                "fstp qword ptr [{r}]",
                a = in(reg) &self,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// The nearest `f32` (see [`F80::to_f64`]).
    #[inline]
    pub fn to_f32(self) -> f32 {
        let mut r = 0.0f32;
        // SAFETY: reads the 10 value bytes of `self` and writes the 4 bytes of `r`,
        // both live locals; the x87 stack is balanced.
        unsafe {
            x87!(
                "fld tbyte ptr [{a}]",
                "fstp dword ptr [{r}]",
                a = in(reg) &self,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// The value with its fraction discarded (rounded toward zero), for |x| < 2^63.
    /// Anything else (larger magnitudes, infinities, NaN) gives `i64::MIN`, the x87's
    /// "integer indefinite".
    #[inline]
    pub fn to_i64_trunc(self) -> i64 {
        let mut r = 0i64;
        // [0]: the caller's control word, [1]: the same with rounding control 11
        // (toward zero).
        let mut cw = [0u16; 2];
        // SAFETY: reads `self`, writes `r` and `cw`, all live locals. The control
        // word is changed only around the one `fistp` and the saved one is loaded
        // back before the block ends; the x87 stack is balanced.
        unsafe {
            x87!(
                "fnstcw word ptr [{cw}]",
                "movzx {t:e}, word ptr [{cw}]",
                "or {t:e}, 0x0c00",
                "mov word ptr [{cw} + 2], {t:x}",
                "fld tbyte ptr [{a}]",
                "fldcw word ptr [{cw} + 2]",
                "fistp qword ptr [{r}]",
                "fldcw word ptr [{cw}]",
                cw = in(reg) &mut cw,
                t = out(reg) _,
                a = in(reg) &self,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// The correctly rounded square root (`fsqrt`).
    #[inline]
    pub fn sqrt(self) -> F80 {
        let mut r = F80::ZERO;
        // SAFETY: reads `self` and writes the 10 value bytes of `r`, both live
        // locals; the x87 stack is balanced.
        unsafe {
            x87!(
                "fld tbyte ptr [{a}]",
                "fsqrt",
                "fstp tbyte ptr [{r}]",
                a = in(reg) &self,
                r = in(reg) &mut r,
            );
        }
        r
    }

    /// True for NaNs and for the invalid encodings, which behave as NaNs: exactly the
    /// values that compare unordered with themselves (C's `x != x`).
    #[inline]
    pub fn is_nan(self) -> bool {
        self.partial_cmp(&self).is_none()
    }
}

/// One two-operand x87 instruction: `st(0) = a <op> b`.
macro_rules! binary_op {
    ($a:expr, $b:expr, $instruction:literal) => {{
        let a: F80 = $a;
        let b: F80 = $b;
        let mut r = F80::ZERO;
        // SAFETY: reads `a` and `b` and writes the 10 value bytes of `r`, all live
        // locals. Two pushes; the store pops one and the last `fstp` the other, so the
        // x87 stack is empty again.
        unsafe {
            x87!(
                "fld tbyte ptr [{b}]",
                "fld tbyte ptr [{a}]",
                $instruction,
                "fstp tbyte ptr [{r}]",
                "fstp st(0)",
                a = in(reg) &a,
                b = in(reg) &b,
                r = in(reg) &mut r,
            );
        }
        r
    }};
}

impl Add for F80 {
    type Output = F80;

    #[inline]
    fn add(self, rhs: F80) -> F80 {
        binary_op!(self, rhs, "fadd st(0), st(1)")
    }
}

impl Sub for F80 {
    type Output = F80;

    #[inline]
    fn sub(self, rhs: F80) -> F80 {
        binary_op!(self, rhs, "fsub st(0), st(1)")
    }
}

impl Mul for F80 {
    type Output = F80;

    #[inline]
    fn mul(self, rhs: F80) -> F80 {
        binary_op!(self, rhs, "fmul st(0), st(1)")
    }
}

impl Div for F80 {
    type Output = F80;

    #[inline]
    fn div(self, rhs: F80) -> F80 {
        binary_op!(self, rhs, "fdiv st(0), st(1)")
    }
}

impl Neg for F80 {
    type Output = F80;

    /// Flips the sign bit (what `fchs` does), also of zeros and NaNs.
    #[inline]
    fn neg(self) -> F80 {
        F80::from_bits(self.mant, self.se ^ SIGN)
    }
}

impl AddAssign for F80 {
    #[inline]
    fn add_assign(&mut self, rhs: F80) {
        *self = *self + rhs;
    }
}

impl SubAssign for F80 {
    #[inline]
    fn sub_assign(&mut self, rhs: F80) {
        *self = *self - rhs;
    }
}

impl MulAssign for F80 {
    #[inline]
    fn mul_assign(&mut self, rhs: F80) {
        *self = *self * rhs;
    }
}

impl PartialEq for F80 {
    /// Numeric equality: -0 equals +0 and a NaN equals nothing.
    #[inline]
    fn eq(&self, other: &F80) -> bool {
        self.partial_cmp(other) == Some(Ordering::Equal)
    }
}

impl PartialOrd for F80 {
    /// `None` when either operand is a NaN (or an invalid encoding), so every
    /// comparison operator is false for them, as in C.
    #[inline]
    fn partial_cmp(&self, other: &F80) -> Option<Ordering> {
        let greater: u8;
        let below: u8;
        let unordered: u8;
        // SAFETY: reads the two operands through valid references. `fucomip` compares
        // st(0) = self with st(1) = other, sets ZF/PF/CF and pops; `fstp st(0)` pops
        // the other (neither changes the flags again), so the x87 stack is empty.
        unsafe {
            x87!(
                "fld tbyte ptr [{b}]",
                "fld tbyte ptr [{a}]",
                "fucomip st(0), st(1)",
                "fstp st(0)",
                "seta {greater}",
                "setb {below}",
                "setp {unordered}",
                a = in(reg) self,
                b = in(reg) other,
                greater = out(reg_byte) greater,
                below = out(reg_byte) below,
                unordered = out(reg_byte) unordered,
            );
        }
        // Unordered sets ZF, PF and CF; less sets only CF; equal only ZF.
        if unordered != 0 {
            None
        } else if greater != 0 {
            Some(Ordering::Greater)
        } else if below != 0 {
            Some(Ordering::Less)
        } else {
            Some(Ordering::Equal)
        }
    }
}

impl From<f64> for F80 {
    #[inline]
    fn from(x: f64) -> F80 {
        F80::from_f64(x)
    }
}

impl From<f32> for F80 {
    #[inline]
    fn from(x: f32) -> F80 {
        F80::from_f32(x)
    }
}

impl From<i64> for F80 {
    #[inline]
    fn from(v: i64) -> F80 {
        F80::from_i64(v)
    }
}

impl From<i32> for F80 {
    #[inline]
    fn from(v: i32) -> F80 {
        F80::from_i64(v as i64)
    }
}

impl From<u64> for F80 {
    #[inline]
    fn from(v: u64) -> F80 {
        F80::from_u64(v)
    }
}

impl fmt::Debug for F80 {
    /// The bit pattern: significand, then the sign-and-exponent word.
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{:016x}:{:04x}", self.mant, self.se)
    }
}
