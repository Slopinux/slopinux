//! Floating-point conversions: f F e E g G a A (C17 7.21.6.1), D-015.
//!
//! Output is exact and correctly rounded: the digits come from the exact decimal
//! expansion in [`super::decimal`], never from floating-point arithmetic or from
//! `core::fmt`.

use super::decimal::{Decimal, DEC_DIGITS};
use super::spec::{Field, FL_HASH, FL_MINUS, FL_PLUS, FL_SPACE, FL_ZERO};
use super::Seg;

/// One formatted double, as the pieces `[prefix][lead][point][frac][zeros][exp]`.
/// The caller adds width padding around them.
pub(super) struct FloatOut {
    /// Sign, and "0x" for %a.
    prefix: [u8; 4],
    nprefix: usize,
    /// Digits before the point (DBL_MAX has 309).
    lead: [u8; 320],
    nlead: usize,
    /// Whether a decimal point follows the leading digits.
    point: bool,
    /// Explicit digits after the point.
    frac: [u8; DEC_DIGITS],
    nfrac: usize,
    /// Zeros that follow the explicit fraction digits, up to the precision.
    zeros: usize,
    /// "e+308", "p-1074", ...
    exp: [u8; 8],
    nexp: usize,
    /// The '0' flag pads after the prefix (finite values only).
    pub zero_ok: bool,
}

impl FloatOut {
    pub fn new() -> FloatOut {
        FloatOut {
            prefix: [0; 4],
            nprefix: 0,
            lead: [0; 320],
            nlead: 0,
            point: false,
            frac: [0; DEC_DIGITS],
            nfrac: 0,
            zeros: 0,
            exp: [0; 8],
            nexp: 0,
            zero_ok: false,
        }
    }

    /// The pieces in output order. The prefix is always piece 0, even when empty:
    /// the '0' flag pads at index 1, right before the leading digits.
    pub fn segs(&self) -> [Seg<'_>; 6] {
        let point: &[u8] = if self.point { b"." } else { b"" };
        [
            Seg::Bytes(&self.prefix[..self.nprefix]),
            Seg::Bytes(&self.lead[..self.nlead]),
            Seg::Bytes(point),
            Seg::Bytes(&self.frac[..self.nfrac]),
            Seg::Fill(b'0', self.zeros),
            Seg::Bytes(&self.exp[..self.nexp]),
        ]
    }

    fn push_prefix(&mut self, c: u8) {
        self.prefix[self.nprefix] = c;
        self.nprefix += 1;
    }

    fn push_lead(&mut self, c: u8) {
        self.lead[self.nlead] = c;
        self.nlead += 1;
    }

    fn push_frac(&mut self, c: u8) {
        self.frac[self.nfrac] = c;
        self.nfrac += 1;
    }

    fn strip_frac_zeros(&mut self) {
        while self.nfrac > 0 && self.frac[self.nfrac - 1] == b'0' {
            self.nfrac -= 1;
        }
    }

    /// Zero fill from the explicit fraction digits up to precision `p`.
    fn fill_to(&mut self, p: i64) {
        self.zeros = usize::try_from(p - self.nfrac as i64).unwrap_or(0);
    }

    /// Writes the exponent suffix: marker, sign, at least `min_digits` decimal
    /// digits.
    fn put_exponent(&mut self, marker: u8, value: i64, min_digits: usize) {
        let mut rev = [0u8; 6];
        let mut n = 0;
        let mut v = value.unsigned_abs();

        self.exp[0] = marker;
        self.exp[1] = if value < 0 { b'-' } else { b'+' };
        self.nexp = 2;
        loop {
            rev[n] = b'0' + (v % 10) as u8;
            n += 1;
            v /= 10;
            // A double's exponent has at most four digits; the bound keeps the
            // index in range whatever is passed.
            if v == 0 || n == rev.len() {
                break;
            }
        }
        while n < min_digits {
            rev[n] = b'0';
            n += 1;
        }
        while n > 0 {
            n -= 1;
            self.exp[self.nexp] = rev[n];
            self.nexp += 1;
        }
    }

    /// %f with precision `p` of an already-rounded value: digits up to position
    /// point + p.
    fn put_fixed(&mut self, dec: &Decimal, p: i64, hash: bool, strip: bool) {
        if dec.len > 0 && dec.point > 0 {
            for i in 0..dec.point {
                self.push_lead(dec.digit_at(i));
            }
        } else {
            self.push_lead(b'0');
        }

        // Explicit fraction digits run to the last significant digit (at most 1074
        // places after the point); the rest of the precision is zero fill. The
        // caller rounded at point + p, so no digit lies beyond the precision.
        let explicit_end = if dec.len > 0 { dec.len as i64 } else { dec.point };
        for i in dec.point..explicit_end {
            self.push_frac(dec.digit_at(i));
        }

        if strip {
            self.strip_frac_zeros();
            self.point = self.nfrac > 0 || hash;
            return;
        }
        self.point = p > 0 || hash;
        self.fill_to(p);
    }

    /// %e with precision `p` of an already-rounded value.
    fn put_expo(&mut self, dec: &Decimal, p: i64, hash: bool, strip: bool, marker: u8) {
        self.push_lead(dec.digit_at(0));
        // The digits after the first, at most p of them.
        let wanted = usize::try_from(p).unwrap_or(0);
        for &digit in dec.d[..dec.len].iter().skip(1).take(wanted) {
            self.push_frac(digit);
        }
        self.put_exponent(marker, if dec.len > 0 { dec.point - 1 } else { 0 }, 2);
        if strip {
            self.strip_frac_zeros();
            self.point = self.nfrac > 0 || hash;
            return;
        }
        self.point = p > 0 || hash;
        self.fill_to(p);
    }

    /// %a: hexadecimal mantissa, binary exponent. `p` is the precision, if any.
    fn put_hex(&mut self, biased: u32, frac52: u64, p: Option<usize>, hash: bool, upper: bool) {
        let hex: &[u8; 16] = if upper { b"0123456789ABCDEF" } else { b"0123456789abcdef" };
        let mut frac = frac52;
        let mut ndig: u32 = 13;
        let (mut lead, e): (u64, i64) = if biased == 0 {
            // Zero prints as 0x0p+0.
            (0, if frac52 == 0 { 0 } else { -1022 })
        } else {
            (1, i64::from(biased) - 1023)
        };

        match p {
            Some(p) if p < 13 => {
                // Round the 4 * (13 - p) dropped bits half to even.
                let p = p as u32;
                let shift = 4 * (13 - p);
                let full = (lead << 52) | frac;
                let mut q = full >> shift;
                let rem = full & ((1u64 << shift) - 1);
                let half = 1u64 << (shift - 1);

                if rem > half || (rem == half && q & 1 != 0) {
                    q += 1;
                }
                ndig = p;
                lead = q >> (4 * ndig);
                frac = q & ((1u64 << (4 * ndig)) - 1);
            }
            Some(p) => self.zeros = p - 13,
            None => {
                // Default: exactly as many digits as the value needs.
                while ndig > 0 && frac & 0xf == 0 {
                    frac >>= 4;
                    ndig -= 1;
                }
            }
        }

        // The leading digit is 0, 1 or, after a rounding carry, 2.
        self.push_lead(hex[(lead & 0xf) as usize]);
        for i in (0..ndig).rev() {
            self.push_frac(hex[((frac >> (4 * i)) & 0xf) as usize]);
        }
        self.put_exponent(if upper { b'P' } else { b'p' }, e, 1);
        self.point = self.nfrac > 0 || self.zeros > 0 || hash;
    }
}

/// Formats `value` for conversion `field.conv` (f F e E g G a A) into `o`, which
/// must be fresh from [`FloatOut::new`].
pub(super) fn format_double(field: &Field, value: f64, o: &mut FloatOut) {
    let bits = value.to_bits();
    let biased = ((bits >> 52) & 0x7ff) as u32;
    let frac52 = bits & ((1u64 << 52) - 1);
    let upper = matches!(field.conv, b'F' | b'E' | b'G' | b'A');
    let hash = field.has(FL_HASH);

    if bits >> 63 != 0 {
        o.push_prefix(b'-');
    } else if field.has(FL_PLUS) {
        o.push_prefix(b'+');
    } else if field.has(FL_SPACE) {
        o.push_prefix(b' ');
    }

    o.zero_ok = field.has(FL_ZERO) && !field.has(FL_MINUS);

    if biased == 0x7ff {
        // Infinity and NaN: never zero padded, '#' and precision do not apply.
        let text: &[u8; 3] = match (frac52 != 0, upper) {
            (true, true) => b"NAN",
            (true, false) => b"nan",
            (false, true) => b"INF",
            (false, false) => b"inf",
        };
        o.lead[..3].copy_from_slice(text);
        o.nlead = 3;
        o.zero_ok = false;
        return;
    }

    if matches!(field.conv, b'a' | b'A') {
        o.push_prefix(b'0');
        o.push_prefix(if upper { b'X' } else { b'x' });
        o.put_hex(biased, frac52, field.precision, hash, upper);
        return;
    }

    let mut dec = if biased == 0 {
        Decimal::exact(frac52, -1074)
    } else {
        Decimal::exact(frac52 | (1u64 << 52), biased as i32 - 1075)
    };

    // A precision is at most MAX_LEN, so the sums below cannot overflow.
    let mut p = field.precision.map_or(6, |p| p as i64);

    match field.conv {
        b'f' | b'F' => {
            dec.round(dec.point + p);
            o.put_fixed(&dec, p, hash, false);
        }
        b'e' | b'E' => {
            dec.round(p + 1);
            o.put_expo(&dec, p, hash, false, if upper { b'E' } else { b'e' });
        }
        _ => {
            // g G
            if p == 0 {
                p = 1;
            }
            // Both styles show p significant digits, so one rounding serves either.
            dec.round(p);
            let x = if dec.len > 0 { dec.point - 1 } else { 0 };
            if p > x && x >= -4 {
                o.put_fixed(&dec, p - 1 - x, hash, !hash);
            } else {
                o.put_expo(&dec, p - 1, hash, !hash, if upper { b'E' } else { b'e' });
            }
        }
    }
}
