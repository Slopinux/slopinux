//! The exact decimal expansion of a double, and its rounding.
//!
//! A finite double is m x 2^e with integers m and e, so its decimal expansion is
//! finite. It is computed exactly with a small big integer in base 10^9 (64-bit
//! arithmetic only), and then rounded once on the digit string, half to even on exact
//! ties (the round-to-nearest mode that glibc also follows). No floating-point
//! arithmetic is used.

/// Capacity for the digits of one expansion. The longest is the smallest
/// subnormal's: 1074 digits after the point, at most 1090 significant ones.
pub(super) const DEC_DIGITS: usize = 1100;

const LIMB_BASE: u64 = 1_000_000_000;
/// m x 5^1074 < 2^53 x 10^751 needs 86 limbs; m x 2^971 < 2^1024 needs 35.
const MAX_LIMBS: usize = 90;

/// A non-negative integer: `n` little-endian limbs, each below `LIMB_BASE`.
struct Big {
    limb: [u32; MAX_LIMBS],
    n: usize,
}

impl Big {
    fn new(mut v: u64) -> Big {
        let mut b = Big { limb: [0; MAX_LIMBS], n: 0 };
        while v != 0 {
            b.limb[b.n] = (v % LIMB_BASE) as u32;
            b.n += 1;
            v /= LIMB_BASE;
        }
        b
    }

    /// `self *= m`, for m < 2^31: limb * m + carry < 10^9 * 2^31 + 2^31 < 2^64.
    fn mul(&mut self, m: u32) {
        let mut carry: u64 = 0;
        for limb in &mut self.limb[..self.n] {
            let x = u64::from(*limb) * u64::from(m) + carry;
            *limb = (x % LIMB_BASE) as u32;
            carry = x / LIMB_BASE;
        }
        // The limb bound above means this never runs out of room; the check keeps
        // the index in bounds without a panic path.
        while carry != 0 && self.n < MAX_LIMBS {
            self.limb[self.n] = (carry % LIMB_BASE) as u32;
            self.n += 1;
            carry /= LIMB_BASE;
        }
    }

    /// Writes the value in decimal without leading zeros; returns the digit count
    /// (0 for zero).
    fn to_dec(&self, out: &mut [u8]) -> usize {
        let mut len = 0;
        for &limb in self.limb[..self.n].iter().rev() {
            let mut v = limb;
            let mut tmp = [0u8; 9];
            for slot in tmp.iter_mut().rev() {
                *slot = b'0' + (v % 10) as u8;
                v /= 10;
            }
            if len == 0 {
                // Most significant limb: drop its leading zeros.
                let skip = tmp[..8].iter().position(|&c| c != b'0').unwrap_or(8);
                let digits = &tmp[skip..];
                out[..digits.len()].copy_from_slice(digits);
                len = digits.len();
            } else {
                out[len..len + 9].copy_from_slice(&tmp);
                len += 9;
            }
        }
        len
    }
}

/// 5^0 .. 5^13; 5^13 < 2^31 keeps `Big::mul` in range.
const POW5: [u32; 14] = [
    1, 5, 25, 125, 625, 3125, 15625, 78125, 390625, 1953125, 9765625, 48828125, 244140625,
    1220703125,
];

/// Decimal digits of a non-negative value: 0.d[0]d[1]... x 10^point, with no leading
/// or trailing zeros; `len` is 0 for zero.
pub(super) struct Decimal {
    pub d: [u8; DEC_DIGITS],
    pub len: usize,
    pub point: i64,
}

impl Decimal {
    /// The exact decimal expansion of mant x 2^exp2 (mant < 2^53,
    /// -1074 <= exp2 <= 971).
    pub fn exact(mant: u64, exp2: i32) -> Decimal {
        let mut dec = Decimal { d: [0; DEC_DIGITS], len: 0, point: 0 };
        if mant == 0 {
            return dec;
        }

        if exp2 >= 0 {
            let mut b = Big::new(mant);
            let mut left = exp2.unsigned_abs();
            while left > 0 {
                let s = left.min(29);
                b.mul(1 << s);
                left -= s;
            }
            dec.len = b.to_dec(&mut dec.d);
            dec.point = dec.len as i64;
        } else {
            // mant / 2^k = integer part + frac / 2^k, and frac / 2^k =
            // frac x 5^k / 10^k: exactly k digits after the point.
            let k = exp2.unsigned_abs() as usize;
            let (ip, fp) = if k < 64 { (mant >> k, mant & ((1u64 << k) - 1)) } else { (0, mant) };
            let mut ilen = 0;
            if ip != 0 {
                ilen = Big::new(ip).to_dec(&mut dec.d);
            }
            let mut b = Big::new(fp);
            let mut left = k;
            while left > 0 {
                let s = left.min(13);
                b.mul(POW5[s]);
                left -= s;
            }
            let mut tmp = [0u8; DEC_DIGITS];
            let flen = b.to_dec(&mut tmp); // fp < 2^k, so fp x 5^k < 10^k: flen <= k
            let zeros = k - flen;
            dec.d[ilen..ilen + zeros].fill(b'0');
            dec.d[ilen + zeros..ilen + k].copy_from_slice(&tmp[..flen]);
            dec.len = ilen + k;
            dec.point = ilen as i64;
        }

        let lead = dec.d[..dec.len].iter().position(|&c| c != b'0').unwrap_or(dec.len);
        if lead > 0 {
            dec.d.copy_within(lead..dec.len, 0);
            dec.len -= lead;
            dec.point -= lead as i64;
        }
        dec.strip_trailing_zeros();
        dec
    }

    fn strip_trailing_zeros(&mut self) {
        while self.len > 0 && self.d[self.len - 1] == b'0' {
            self.len -= 1;
        }
    }

    /// Keeps the first `r` significant digits, rounding half to even. Because
    /// trailing zeros are stripped, any digit after d[r] means "more than half".
    /// r <= 0 rounds the whole value against one unit at position r (a result of
    /// zero sets `len` to 0).
    pub fn round(&mut self, r: i64) {
        if self.len == 0 || r >= self.len as i64 {
            return;
        }
        if r < 0 {
            self.len = 0; // below half a unit: rounds to zero
            return;
        }
        let r = r as usize;
        let rd = self.d[r];
        let more = self.len > r + 1;
        let odd = r > 0 && (self.d[r - 1] - b'0') & 1 != 0;
        let up = rd > b'5' || (rd == b'5' && (more || odd));

        self.len = r;
        if up {
            match self.d[..r].iter().rposition(|&c| c != b'9') {
                // Every kept digit was a 9 (or none was kept): the value becomes
                // one unit of the next decimal place up.
                None => {
                    self.d[0] = b'1';
                    self.len = 1;
                    self.point += 1;
                }
                Some(i) => {
                    self.d[i] += 1;
                    self.len = i + 1;
                }
            }
        }
        self.strip_trailing_zeros();
    }

    /// Digit at position `i` of the value (0 = first significant digit); positions
    /// outside the stored digits are zeros.
    pub fn digit_at(&self, i: i64) -> u8 {
        match usize::try_from(i) {
            Ok(i) if i < self.len => self.d[i],
            _ => b'0',
        }
    }
}
