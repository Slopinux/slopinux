"""Binary floating-point formats for Slopinux's build-time maths generators (D-018).

Exact rational arithmetic (fractions) only: rounding to float, double and x87 long
double, neighbours of an exact or approximated value, and the x87 80-bit encoding.
Shared by sloplibc/gen/gen-math-consts.py and
tests/sloplibc/gen/gen-math-transcendental.py, which load it by path.
"""

from __future__ import annotations

from fractions import Fraction

# ---------------------------------------------------------------------------
# Formats


class Fmt:
    def __init__(self, name, code, prec, emin, emax):
        self.name = name      # C type name, for comments
        self.code = code      # type code in the table: 0 float, 1 double, 2 long double
        self.prec = prec      # significand bits, including the leading bit
        self.emin = emin      # exponent of the smallest normal number
        self.emax = emax      # exponent of the largest finite number

    @property
    def min_sub(self):
        return Fraction(2) ** (self.emin - self.prec + 1)

    @property
    def max_finite(self):
        return (2 - Fraction(2) ** (1 - self.prec)) * Fraction(2) ** self.emax

    def ulp_at(self, mag: Fraction) -> Fraction:
        """Spacing of representable numbers at magnitude mag (mag > 0, finite range)."""
        e = exponent_of(mag)
        if e < self.emin:
            e = self.emin
        return Fraction(2) ** (e - self.prec + 1)


FLOAT = Fmt("float", 0, 24, -126, 127)
DOUBLE = Fmt("double", 1, 53, -1022, 1023)
LDOUBLE = Fmt("long double", 2, 64, -16382, 16383)
FORMATS = (FLOAT, DOUBLE, LDOUBLE)

# Special values are tagged tuples; finite values are (sign, Fraction magnitude) so
# that signed zeros are kept.
NAN = ("nan",)
POS_INF = ("inf", 0)
NEG_INF = ("inf", 1)


def fin(sign: int, mag: Fraction):
    return ("fin", sign, Fraction(mag))


def from_frac(v: Fraction):
    return fin(1 if v < 0 else 0, abs(v))


def exponent_of(mag: Fraction) -> int:
    """floor(log2(mag)) for mag > 0, exactly."""
    e = mag.numerator.bit_length() - mag.denominator.bit_length()
    if Fraction(2) ** e > mag:
        e -= 1
    elif Fraction(2) ** (e + 1) <= mag:
        e += 1
    return e


def is_representable(mag: Fraction, f: Fmt) -> bool:
    if mag == 0:
        return True
    if mag > f.max_finite:
        return False
    q = mag / f.ulp_at(mag)
    return q.denominator == 1


def round_down_mag(mag: Fraction, f: Fmt) -> Fraction:
    """Largest representable magnitude <= mag (mag finite, >= 0; may exceed max)."""
    if mag >= f.max_finite:
        return f.max_finite
    if mag == 0:
        return Fraction(0)
    u = f.ulp_at(mag)
    return (mag // u) * u


def next_up_mag(m: Fraction, f: Fmt):
    """Next representable magnitude above m (m representable, >= 0), or None for inf."""
    if m >= f.max_finite:
        return None
    if m == 0:
        return f.min_sub
    u = f.ulp_at(m)
    return m + u


def round_nearest(v, f: Fmt):
    """Correctly rounded (ties to even) value of an exact v, as a tagged value."""
    if v[0] != "fin":
        return v
    sign, mag = v[1], v[2]
    if mag == 0:
        return v
    lo = round_down_mag(mag, f)
    if lo == mag:
        return fin(sign, mag)
    hi = next_up_mag(lo, f)
    if hi is None:  # beyond max: overflow threshold is max + ulp/2
        half = f.ulp_at(f.max_finite) / 2
        return ("inf", sign) if mag >= f.max_finite + half else fin(sign, f.max_finite)
    d_lo, d_hi = mag - lo, hi - mag
    if d_lo < d_hi:
        return fin(sign, lo)
    if d_hi < d_lo:
        return fin(sign, hi)
    # tie: even significand
    u = f.ulp_at(lo) if lo != 0 else f.min_sub
    return fin(sign, lo) if (lo / u) % 2 == 0 else fin(sign, hi)


# ---------------------------------------------------------------------------
# Encoding as x87 long double bits


def ld_bits(v):
    """(mant, se) of a tagged value; finite values must be long double values."""
    if v[0] == "nan":
        return 0xC000000000000000, 0x7FFF
    if v[0] == "inf":
        return 0x8000000000000000, 0x7FFF | (v[1] << 15)
    sign, mag = v[1], v[2]
    se_sign = sign << 15
    if mag == 0:
        return 0, se_sign
    assert is_representable(mag, LDOUBLE), mag
    e = exponent_of(mag)
    if e < LDOUBLE.emin:  # subnormal: exponent field 0, value mant * 2^(emin - 63)
        mant = mag / Fraction(2) ** (LDOUBLE.emin - 63)
        assert mant.denominator == 1
        return int(mant), se_sign
    mant = mag / Fraction(2) ** (e - 63)
    assert mant.denominator == 1 and int(mant) >> 63 == 1
    return int(mant), se_sign | (e + 16383)


def fmt_value(v):
    m, se = ld_bits(v)
    return f"0x{m:016x}UL, 0x{se:04x}"


def c_ld_literal(v) -> str:
    """A C long double literal with exactly this value (finite values only)."""
    if v[0] != "fin":
        raise ValueError("only finite constants")
    sign, mag = v[1], v[2]
    if mag == 0:
        return "-0.0L" if sign else "0.0L"
    e = exponent_of(mag)
    mant = mag / Fraction(2) ** (e - 63)
    assert mant.denominator == 1, "not a long double value"
    return f"{'-' if sign else ''}0x{int(mant):016x}p{e - 63}L"


def ld_pair(x: Fraction):
    """(hi, lo) long doubles with hi = RN(x), lo = RN(x - hi): x to about 128 bits."""
    hi = round_nearest(from_frac(x), LDOUBLE)
    hv = -hi[2] if hi[1] else hi[2]
    lo = round_nearest(from_frac(x - hv), LDOUBLE)
    return hi, lo


def value_of(v) -> Fraction:
    assert v[0] == "fin"
    return -v[2] if v[1] else v[2]


def neighbours(x: Fraction, err: Fraction, f: Fmt, exact: bool = False):
    """The two representable neighbours (lo, hi) of a real value known as x +- err.

    For an exact value (exact=True, err ignored) that is representable, both are that
    value; an exact value that is not representable (x^2 needing 128 bits, 2^-20000)
    gets its two neighbours like any other. Otherwise the interval [x - err, x + err]
    must not contain a representable number, so that the neighbours are determined;
    ValueError if it does (the caller then needs more precision or must treat the case
    as exact). Overflow follows round-to-nearest:
    beyond max + ulp/2 the only answer is infinity; between max and that threshold
    both max and infinity are accepted.
    """
    if exact:
        if is_representable(abs(x), f):
            r = fin(1 if x < 0 else 0, abs(x))
            return r, r
        err = Fraction(0)
    sign = 1 if x < 0 else 0
    lo_m, hi_m = abs(x) - err, abs(x) + err
    if lo_m <= 0:
        raise ValueError("value too close to zero for its error bound")
    if lo_m > f.max_finite:
        half = f.ulp_at(f.max_finite) / 2
        if lo_m >= f.max_finite + half:
            r = ("inf", sign)
            return r, r
        if hi_m < f.max_finite + half:
            return fin(sign, f.max_finite), ("inf", sign)
        raise ValueError("value straddles the overflow threshold")
    down = round_down_mag(lo_m, f)
    up = next_up_mag(down, f)
    if down == lo_m or (up is not None and up <= hi_m):
        raise ValueError("a representable number lies within the error bound")
    up_v = ("inf", sign) if up is None else fin(sign, up)
    return fin(sign, down), up_v
