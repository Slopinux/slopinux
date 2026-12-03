#!/usr/bin/env python3
"""Generate tests/sloplibc/math-trans-cases.h: expected results for the Stage 2 #8 maths
functions (D-018) in float, double and long double.

Build-time tool, kept in the repository (D-018). It uses only the Python standard
library: exact rational arithmetic (fractions) for the exact helpers, and the decimal
module at high precision as the oracle for the transcendental functions.

For every case the table holds the two representable neighbours (lo, hi) of the exact
result in the case's type. A result is accepted when it equals one of them bit for bit
(error below 1 ulp); for exact operations lo == hi is the correctly rounded value. A
NaN result only has to be a NaN. Every value is stored as an x87 80-bit long double bit
pattern (64-bit significand, 16-bit sign and exponent): every float and double is
exactly a long double.

Usage: gen-math-transcendental.py > tests/sloplibc/math-trans-cases.h
The output is deterministic (fixed random seed).
"""

from __future__ import annotations

import random
import sys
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


# ---------------------------------------------------------------------------
# Value generators


def random_in(f: Fmt, rng: random.Random, emin=None, emax=None, sub=False):
    """A random finite value of format f (exponent range optional)."""
    lo_e = f.emin if emin is None else emin
    hi_e = f.emax if emax is None else emax
    sign = rng.randrange(2)
    if sub:
        k = rng.randrange(1, 2 ** (f.prec - 1))
        return fin(sign, k * f.min_sub)
    e = rng.randint(lo_e, hi_e)
    m = rng.randrange(2 ** (f.prec - 1), 2 ** f.prec)
    return fin(sign, Fraction(m) * Fraction(2) ** (e - f.prec + 1))


def specials(f: Fmt):
    one = Fraction(1)
    vals = [fin(0, 0), fin(1, 0), POS_INF, NEG_INF, NAN,
            fin(0, one), fin(1, one), fin(0, Fraction(1, 2)), fin(0, Fraction(3, 2)),
            fin(0, f.min_sub), fin(1, f.min_sub), fin(0, Fraction(2) ** f.emin),
            fin(0, Fraction(2) ** f.emin - f.min_sub), fin(0, f.max_finite),
            fin(1, f.max_finite)]
    return vals


# ---------------------------------------------------------------------------
# Cases

OPS = ["FREXP", "LDEXP", "SCALBN", "MODF"]
OP = {name: i for i, name in enumerate(OPS)}

ZERO = fin(0, 0)


class Case:
    def __init__(self, op, f, a, lo, hi, n=0, b=ZERO, out2=ZERO):
        self.op, self.f, self.a, self.lo, self.hi = op, f, a, lo, hi
        self.n, self.b, self.out2 = n, b, out2


def exact_case(op, f, a, result, **kw):
    r = round_nearest(result, f)
    return Case(op, f, a, r, r, **kw)


def frexp_case(f, a):
    if a[0] != "fin" or a[2] == 0:
        # zeros return themselves with exponent 0; inf/NaN return themselves (the
        # exponent is unspecified; sloplibc sets 0)
        return Case("FREXP", f, a, a, a, n=0)
    sign, mag = a[1], a[2]
    e = exponent_of(mag) + 1          # mag = frac * 2^e, frac in [1/2, 1)
    return exact_case("FREXP", f, a, fin(sign, mag / Fraction(2) ** e), n=e)


def scale_case(op, f, a, n):
    if a[0] != "fin":
        return Case(op, f, a, a, a, n=n)
    sign, mag = a[1], a[2]
    # Beyond the format's span the outcome is fixed (overflow, or below half the
    # smallest subnormal); clamping keeps the exact arithmetic small.
    span = f.emax - f.emin + f.prec + 2
    k = max(-span, min(span, n))
    return exact_case(op, f, a, fin(sign, mag * Fraction(2) ** k), n=n)


def modf_case(f, a):
    if a[0] == "nan":
        return Case("MODF", f, a, NAN, NAN, out2=NAN)
    if a[0] == "inf":
        return Case("MODF", f, a, fin(a[1], 0), fin(a[1], 0), out2=a)
    sign, mag = a[1], a[2]
    ip = Fraction(mag.numerator // mag.denominator)
    return Case("MODF", f, a, fin(sign, mag - ip), fin(sign, mag - ip),
                out2=fin(sign, ip))


def helper_cases(rng: random.Random):
    cases = []
    for f in FORMATS:
        vals = specials(f)
        vals += [random_in(f, rng) for _ in range(40)]
        vals += [random_in(f, rng, sub=True) for _ in range(15)]
        vals += [random_in(f, rng, emin=-4, emax=f.prec + 2) for _ in range(40)]
        for a in vals:
            cases.append(frexp_case(f, a))
            cases.append(modf_case(f, a))
        span = f.emax - f.emin + f.prec
        shifts = [0, 1, -1, 7, -7, f.emax, -f.emax, f.emin, -f.emin, span, -span,
                  span + 1, -span - 1, 2 ** 31 - 1, -2 ** 31]
        for a in vals:
            for n in rng.sample(shifts, 4) + [rng.randint(-span - 5, span + 5)]:
                cases.append(scale_case(rng.choice(["LDEXP", "SCALBN"]), f, a, n))
        # Rounding into the subnormal range, including ties to even, and overflow.
        for _ in range(40):
            m = rng.randrange(2 ** (f.prec - 1), 2 ** f.prec)
            a = fin(rng.randrange(2), Fraction(m) * Fraction(2) ** (1 - f.prec))
            n = f.emin - rng.randint(1, f.prec + 1)
            cases.append(scale_case("SCALBN", f, a, n))
        # x < 1 with n just below emin: an implementation that pre-scales by 2^emin
        # would round twice here (once into the subnormal range, once more after).
        for _ in range(60):
            m = rng.randrange(2 ** (f.prec - 1), 2 ** f.prec)
            a = fin(rng.randrange(2), Fraction(m) * Fraction(2) ** (-f.prec - rng.randint(0, 8)))
            n = f.emin - rng.randint(1, 10)
            cases.append(scale_case(rng.choice(["LDEXP", "SCALBN"]), f, a, n))
        for n in (f.emax, f.emax + 1):
            cases.append(scale_case("SCALBN", f, fin(0, Fraction(3, 2)), n))
            cases.append(scale_case("LDEXP", f, fin(1, 2 - Fraction(2) ** (1 - f.prec)), n))
        for k in (1, 2, 3, 5):  # k * 2^(emin - prec): ties for k odd
            cases.append(scale_case("SCALBN", f, fin(0, Fraction(k)),
                                    f.emin - f.prec))
    return cases


# ---------------------------------------------------------------------------
# Output


def emit(cases):
    out = []
    out.append("/*")
    out.append(" * Expected results of the Stage 2 #8 maths functions (D-018).")
    out.append(f" * GENERATED by tests/sloplibc/gen/gen-math-transcendental.py: do not")
    out.append(f" * edit by hand. {len(cases)} cases.")
    out.append(" *")
    out.append(" * Values are x87 long double bit patterns (significand, sign|exponent).")
    out.append(" * A result passes when it equals lo or hi bit for bit (lo == hi for")
    out.append(" * exact operations); a NaN lo means any NaN. n is the int argument")
    out.append(" * (ldexp/scalbn) or the expected exponent (frexp); out2 is modf's")
    out.append(" * integral part.")
    out.append(" */")
    out.append("")
    out.append("enum mt_op { " + ", ".join(f"MT_{o}" for o in OPS) + " };")
    out.append("enum mt_type { MT_FLOAT, MT_DOUBLE, MT_LDOUBLE };")
    out.append("")
    out.append("struct mt_val {")
    out.append("    unsigned long m;")
    out.append("    unsigned short se;")
    out.append("};")
    out.append("")
    out.append("struct mt_case {")
    out.append("    unsigned char op;")
    out.append("    unsigned char type;")
    out.append("    int n;")
    out.append("    struct mt_val a, b, lo, hi, out2;")
    out.append("};")
    out.append("")
    out.append("static const struct mt_case mt_cases[] = {")
    for c in cases:
        out.append(f"    {{MT_{c.op}, {c.f.code}, {c.n}, {{{fmt_value(c.a)}}}, "
                   f"{{{fmt_value(c.b)}}}, {{{fmt_value(c.lo)}}}, "
                   f"{{{fmt_value(c.hi)}}}, {{{fmt_value(c.out2)}}}}},")
    out.append("};")
    return "\n".join(out) + "\n"


def main() -> int:
    rng = random.Random(20261203)
    cases = helper_cases(rng)
    sys.stdout.write(emit(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
