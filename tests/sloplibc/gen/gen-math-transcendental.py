#!/usr/bin/env python3
"""Generate tests/sloplibc/libc-test/mtrans_cases.rs: expected results for the
transcendental maths functions (D-018) in float, double and long double.

Build-time tool, kept in the repository (D-018). It uses only the Python standard
library: exact rational arithmetic (fractions) for the exact helpers, and the decimal
module at high precision as the oracle for the transcendental functions.

For every case the table holds the two representable neighbours (lo, hi) of the exact
result in the case's type. A result is accepted when it equals one of them bit for bit
(error below 1 ulp); for exact operations lo == hi is the correctly rounded value. A
NaN result only has to be a NaN. Every value is stored as an x87 80-bit long double bit
pattern (64-bit significand, 16-bit sign and exponent): every float and double is
exactly a long double.

Requirements: CPython 3.11 or later (sys.set_int_max_str_digits) on x86_64 Linux with
glibc's libm.so.6 for the cross-check, whose long double functions must be the x87
ones (run it on a real x86_64 CPU or a faithful emulator).

Usage: gen-math-transcendental.py > tests/sloplibc/libc-test/mtrans_cases.rs
The output is deterministic (fixed random seed).
"""

from __future__ import annotations

import random
import sys
from fractions import Fraction

# ---------------------------------------------------------------------------
# Formats, rounding and encoding (shared module, loaded by path because -I keeps the
# script's directory off sys.path)

import importlib.util as _ilu
from pathlib import Path as _Path

_spec = _ilu.spec_from_file_location(
    "fpformat", _Path(__file__).resolve().parents[3] / "sloplibc" / "gen" / "fpformat.py")
fp = _ilu.module_from_spec(_spec)
_spec.loader.exec_module(fp)
Fmt, FLOAT, DOUBLE, LDOUBLE, FORMATS = fp.Fmt, fp.FLOAT, fp.DOUBLE, fp.LDOUBLE, fp.FORMATS
NAN, POS_INF, NEG_INF = fp.NAN, fp.POS_INF, fp.NEG_INF
fin, from_frac, exponent_of, round_nearest = fp.fin, fp.from_frac, fp.exponent_of, fp.round_nearest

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

HELPER_OPS = ["FREXP", "LDEXP", "SCALBN", "MODF"]
# Unary functions: C name of the double version; the others add f and l.
UNARY = ["exp", "exp2", "expm1", "log", "log2", "log10", "log1p", "sin", "cos", "tan",
         "asin", "acos", "atan", "sinh", "cosh", "tanh", "cbrt"]
# Binary functions (two floating arguments).
BINARY = ["pow", "atan2", "hypot"]
OPS = HELPER_OPS + [u.upper() for u in UNARY] + [b.upper() for b in BINARY]
OP = {name: i for i, name in enumerate(OPS)}

ZERO = fin(0, 0)


class Case:
    def __init__(self, op, f, a, lo, hi, n=0, b=ZERO, out2=ZERO):
        # Inputs must be values of the case's type, or the C side (and glibc) would see
        # a rounded argument.
        for v in (a, b):
            if v[0] == "fin" and not fp.is_representable(v[2], f):
                raise SystemExit(f"{op} {f.name}: argument {v} is not a {f.name}")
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
# Oracle: decimal at high precision (D-018)

import ctypes
import decimal

# Exact decimal forms of long double subnormals have about 11,500 digits; this tool only
# converts its own generated values.
sys.set_int_max_str_digits(0)

PREC = 80          # decimal digits; results carry a relative error below 10^-75


def dec_exact(x: Fraction) -> decimal.Decimal:
    """x (a binary fraction p / 2^k) as an exact Decimal: p * 5^k * 10^-k."""
    k = x.denominator.bit_length() - 1
    assert x.denominator == 1 << k
    # The constructor is exact; arithmetic such as scaleb() would round to the
    # current context's precision (28 digits by default).
    d = decimal.Decimal(f"{x.numerator * 5 ** k}E-{k}")
    assert Fraction(d) == x
    return d


def ctx(prec):
    return decimal.Context(prec=prec, rounding=decimal.ROUND_HALF_EVEN,
                           Emax=10 ** 8, Emin=-10 ** 8)


def digits_below_one(x: Fraction) -> int:
    """About how many decimal digits |x| (< 1) has before its first significant one."""
    if x == 0 or abs(x) >= 1:
        return 0
    return int((-exponent_of(abs(x))) * 0.30103) + 2


LN2 = Fraction(ctx(PREC + 40).ln(decimal.Decimal(2)))

# pi by Gauss-Legendre in decimal (independent of the Machin integer computation that
# produces the runtime constants), with enough digits to reduce any long double.
PI_DIGITS = 5300


def _gauss_legendre_pi(digits: int) -> decimal.Decimal:
    c = ctx(digits + 20)
    a, b = decimal.Decimal(1), c.divide(1, c.sqrt(decimal.Decimal(2)))
    t, p = c.divide(1, 4), decimal.Decimal(1)
    for _ in range(digits.bit_length() + 4):
        an = c.divide(c.add(a, b), 2)
        b = c.sqrt(c.multiply(a, b))
        t = c.subtract(t, c.multiply(p, c.multiply(c.subtract(a, an), c.subtract(a, an))))
        a, p = an, c.multiply(p, 2)
    return c.divide(c.multiply(c.add(a, b), c.add(a, b)), c.multiply(4, t))


PI_DEC = _gauss_legendre_pi(PI_DIGITS)
assert str(PI_DEC).startswith("3.14159265358979323846264338327950288419716939937510")


def _sin_cos_taylor(r: decimal.Decimal, prec: int):
    """sin r and cos r for |r| <= 1 by Taylor series at prec digits."""
    c = ctx(prec + 10)
    s = co = decimal.Decimal(0)
    term, n = decimal.Decimal(1), 0
    eps = decimal.Decimal(10) ** -(prec + 8)
    while True:
        if n % 4 == 0:
            co = c.add(co, term)
        elif n % 4 == 1:
            s = c.add(s, term)
        elif n % 4 == 2:
            co = c.subtract(co, term)
        else:
            s = c.subtract(s, term)
        n += 1
        term = c.divide(c.multiply(term, r), n)
        if abs(term) < eps and n > 2:
            return s, co


PI_FRAC = Fraction(PI_DEC)
PI_ERR = Fraction(1, 10 ** (PI_DIGITS - 10))


def atan_oracle(t: Fraction):
    """(value, err) of atan(t) for t >= 0, by Newton's method on tan(theta) = t with the
    decimal sin/cos above (independent of the runtime's angle-halving series)."""
    if t == 0:
        return Fraction(0), Fraction(0)
    if t > 1:
        v, e = atan_oracle(1 / t)
        return PI_FRAC / 2 - v, e + PI_ERR
    if t < Fraction(2) ** -40:
        return t - t ** 3 / 3 + t ** 5 / 5, t ** 7
    import math as _m
    c = ctx(PREC + 30)
    td = c.divide(decimal.Decimal(t.numerator), decimal.Decimal(t.denominator))
    theta = decimal.Decimal(repr(_m.atan(float(t))))
    for _ in range(7):    # quadratic convergence from 1e-16
        sn, cs = _sin_cos_taylor(theta, PREC + 30)
        theta = c.subtract(theta, c.multiply(cs, c.subtract(sn, c.multiply(td, cs))))
    v = Fraction(theta)
    return v, abs(v) * Fraction(1, 10 ** (PREC + 15)) + Fraction(1, 10 ** (PREC + 20))


def sqrt_frac(x: Fraction) -> Fraction:
    """sqrt of an exact binary fraction x >= 0, to about PREC + 30 digits."""
    return Fraction(ctx(PREC + 40).sqrt(dec_exact(x)))


def trig_oracle(name: str, x: Fraction):
    """(value, err) of sin, cos or tan for finite x != 0 (|x| >= 2^-40)."""
    digits = len(str(abs(x.numerator) // x.denominator)) + PREC + 40
    c = ctx(digits)
    pi2 = c.divide(PI_DEC, 2)
    xd = dec_exact(x)
    k = c.divide(xd, pi2).to_integral_value(rounding=decimal.ROUND_HALF_EVEN)
    r = c.subtract(xd, c.multiply(k, pi2))           # |r| <= pi/4, error ~ 10^-(PREC+30)
    s, co = _sin_cos_taylor(r, PREC + 20)
    # Convert before negating: unary minus on a Decimal rounds to the default context's
    # 28 digits (-(1 - 2.4e-30) would become -1).
    s, co = Fraction(s), Fraction(co)
    q = int(k) % 4
    sv, cv = [(s, co), (co, -s), (-s, -co), (-co, s)][q]
    e = Fraction(1, 10 ** (PREC + 10))               # absolute error of sv and cv
    if name == "sin":
        return sv, e
    if name == "cos":
        return cv, e
    v = sv / cv
    return v, abs(v) * 4 * e * (1 / abs(sv) + 1 / abs(cv))


def oracle(name: str, x: Fraction):
    """(value, err, exact) for a finite argument: |true - value| <= err."""
    rel = Fraction(1, 10 ** (PREC - 5))
    # Beyond every format's range the result is decided: stand-ins far outside it.
    limit = 17000 if name == "exp2" else 12000
    if name.startswith("exp") and x > limit:
        return Fraction(2) ** 20000, Fraction(0), False
    if name.startswith("exp") and x < -limit:
        tiny = Fraction(2) ** -20000
        return (tiny - 1 if name == "expm1" else tiny), Fraction(0), False
    if name == "expm1" and x != 0 and abs(x) < Fraction(2) ** -40:
        # x + x^2/2 + x^3/6 exactly; the rest is below x^4
        return x + x * x / 2 + x ** 3 / 6, x ** 4, False
    if name in ("exp", "exp2") and x != 0 and abs(x) < Fraction(2) ** -40:
        # 1 + y + y^2/2 + y^3/6 in exact rationals; the rest is below y^4 for tiny y.
        # (Decimal at PREC digits cannot separate 1 + 2^-16445 from 1.)
        y = x if name == "exp" else x * LN2
        err = y ** 4 + (abs(x) * Fraction(1, 10 ** (PREC + 30)) if name == "exp2" else 0)
        return 1 + y + y * y / 2 + y ** 3 / 6, err, False
    if name == "exp":
        if x == 0:
            return Fraction(1), Fraction(0), True
        v = Fraction(ctx(PREC).exp(dec_exact(x)))
        return v, abs(v) * rel, False
    if name == "exp2":
        if x.denominator == 1:
            return Fraction(2) ** int(x), Fraction(0), True
        c = ctx(PREC + 10)
        ln2 = c.divide(decimal.Decimal(LN2.numerator), decimal.Decimal(LN2.denominator))
        v = Fraction(c.exp(c.multiply(dec_exact(x), ln2)))
        return v, abs(v) * rel, False
    if name == "expm1":
        if x == 0:
            return Fraction(0), Fraction(0), True
        # e^x to its own relative precision, then subtract 1 exactly: the error is
        # relative to e^x (not to e^x - 1, which may be -1 + tiny or tiny itself).
        extra = digits_below_one(x)
        e = Fraction(ctx(PREC + extra).exp(dec_exact(x)))
        return e - 1, e * Fraction(1, 10 ** (PREC + extra - 5)), False
    if name in ("log", "log2", "log10"):
        if x == 1:
            return Fraction(0), Fraction(0), True
        # x = p / 2^k in lowest terms is a power of two exactly when p is
        if name == "log2" and x.numerator & (x.numerator - 1) == 0:
            return Fraction(exponent_of(x)), Fraction(0), True
        if name == "log10" and x.denominator == 1:
            n = x.numerator
            k = 0
            while n % 10 == 0:
                n //= 10
                k += 1
            if n == 1:
                return Fraction(k), Fraction(0), True
        c = ctx(PREC)
        d = dec_exact(x)
        if name == "log":
            v = Fraction(c.ln(d))
        elif name == "log10":
            v = Fraction(c.log10(d))
        else:
            c2 = ctx(PREC + 10)
            v = Fraction(c2.divide(c2.ln(d), c2.ln(decimal.Decimal(2))))
        return v, abs(v) * rel, False
    if name == "atan":
        v, e = atan_oracle(abs(x))
        return (-v if x < 0 else v), e, False
    if name == "asin":
        if abs(x) < Fraction(2) ** -40:
            return x + x ** 3 / 6 + 3 * x ** 5 / 40, abs(x) ** 7, False
        if abs(x) == 1:
            return x * PI_FRAC / 2, PI_ERR, False
        rt = sqrt_frac(1 - x * x)
        v, e = atan_oracle(abs(x) / rt)
        return (-v if x < 0 else v), e + abs(v) * Fraction(1, 10 ** (PREC + 20)), False
    if name == "acos":
        if x == 1:
            return Fraction(0), Fraction(0), True
        if x == -1:
            return PI_FRAC, PI_ERR, False
        if x == 0:
            return PI_FRAC / 2, PI_ERR, False
        rt = sqrt_frac(1 - x * x)
        v, e = atan_oracle(rt / abs(x))
        e += abs(v) * Fraction(1, 10 ** (PREC + 20))
        return (PI_FRAC - v if x < 0 else v), e + PI_ERR, False
    if name in ("sinh", "cosh", "tanh"):
        ax = abs(x)
        sg = -1 if x < 0 else 1
        if ax < Fraction(2) ** -40:       # exact polynomials, generous remainders
            if name == "sinh":
                return x + x ** 3 / 6 + x ** 5 / 120, ax ** 7, False
            if name == "cosh":
                return 1 + x * x / 2 + x ** 4 / 24, x ** 6, False
            return x - x ** 3 / 3 + 2 * x ** 5 / 15, ax ** 7, False
        if ax > 12000:                    # far beyond every range
            if name == "tanh":
                return sg * (1 - Fraction(2) ** -30000), Fraction(0), False
            return (sg if name == "sinh" else 1) * Fraction(2) ** 20000, Fraction(0), False
        prec = PREC + digits_below_one(ax)
        if name == "tanh":
            # tanh = 1 - 2/(e2 + 1): the only error is in that term, relative to it
            # (a fixed bound would swamp it once tanh is within 1e-75 of 1)
            e2 = Fraction(ctx(prec).exp(dec_exact(2 * ax)))
            tail = 2 / (e2 + 1)
            return sg * (1 - tail), tail * Fraction(1, 10 ** (prec - 5)), False
        e = Fraction(ctx(prec).exp(dec_exact(ax)))
        err = e * Fraction(1, 10 ** (prec - 5))
        if name == "sinh":
            return sg * (e - 1 / e) / 2, err, False
        return (e + 1 / e) / 2, err, False
    if name == "cbrt":
        if x == 0:
            return x, Fraction(0), True
        ax = abs(x)
        p, k = ax.numerator, ax.denominator.bit_length() - 1
        pad = (-k) % 3                    # make the power of two a multiple of 3
        r = iroot(p << pad, 3)
        if r is not None:
            v = Fraction(r, 1 << ((k + pad) // 3))
            return (-v if x < 0 else v), Fraction(0), True
        c = ctx(PREC + 20)
        v = Fraction(c.exp(c.divide(c.ln(dec_exact(ax)), 3)))
        return (-v if x < 0 else v), v * Fraction(1, 10 ** (PREC - 5)), False
    if name in ("sin", "cos", "tan"):
        if abs(x) < Fraction(2) ** -40:   # exact polynomials, generous remainders
            if name == "sin":
                return x - x ** 3 / 6 + x ** 5 / 120, abs(x) ** 7, False
            if name == "cos":
                return 1 - x * x / 2 + x ** 4 / 24, x ** 6, False
            return x + x ** 3 / 3 + 2 * x ** 5 / 15, abs(x) ** 7, False
        v, err = trig_oracle(name, x)
        return v, err, False
    if name == "log1p":
        if x == 0:
            return Fraction(0), Fraction(0), True
        if abs(x) < Fraction(2) ** -40:
            # x - x^2/2 + x^3/3 - x^4/4, the rest below |x|^5
            return x - x * x / 2 + x ** 3 / 3 - x ** 4 / 4, abs(x) ** 5, False
        # 1 + x exactly: x = p / 2^k has k decimal digits after the point, plus the
        # integer digits.
        k = x.denominator.bit_length()
        int_digits = len(str(abs(x.numerator) // x.denominator + 1))
        c_exact = ctx(k + int_digits + 10)
        one_plus = c_exact.add(decimal.Decimal(1), dec_exact(x))
        assert Fraction(one_plus) == 1 + x
        v = Fraction(ctx(PREC).ln(one_plus))
        return v, abs(v) * rel, False
    raise ValueError(name)


def special_result(name: str, a):
    """Result for NaN/inf/zero arguments where C17 Annex F fixes it, else None."""
    if a[0] == "nan":
        return NAN
    if a[0] == "inf":
        neg = a[1] == 1
        if name in ("exp", "exp2"):
            return fin(0, 0) if neg else POS_INF
        if name == "expm1":
            return fin(1, 1) if neg else POS_INF
    if a[0] == "fin" and a[2] == 0 and name in ("expm1", "log1p"):
        return a  # expm1(+-0) = log1p(+-0) = +-0
    if name in ("log", "log2", "log10"):
        if a[0] == "inf":
            return NAN if a[1] else POS_INF
        if a[2] == 0:
            return NEG_INF            # log(+-0) = -inf
        if a[1]:
            return NAN                # log(x < 0)
    if name in ("sin", "cos", "tan"):
        if a[0] == "inf":
            return NAN
        if a[2] == 0:
            return fin(0, 1) if name == "cos" else a   # sin/tan keep the zero's sign
    if name in ("sinh", "cosh", "tanh", "cbrt"):
        if a[0] == "inf":
            if name == "cosh":
                return POS_INF
            if name == "tanh":
                return fin(a[1], 1)
            return a
        if a[2] == 0:
            return fin(0, 1) if name == "cosh" else a
    if name == "atan":
        if a[0] == "inf":
            return ("pim", 2, a[1])                     # +-pi/2
        if a[2] == 0:
            return a
    if name in ("asin", "acos"):
        if a[0] == "inf" or a[2] > 1:
            return NAN
        if a[2] == 0 and name == "asin":
            return a
    if name == "log1p":
        if a[0] == "inf":
            return NAN if a[1] else POS_INF
        v = fp.value_of(a)
        if v == -1:
            return NEG_INF
        if v < -1:
            return NAN
    return None


# Cross-check against the host glibc libm (an independent implementation). glibc is
# not exact either, so the bound is loose: it only has to catch a wrong oracle.
CROSS_ULPS = 4
_libm = ctypes.CDLL("libm.so.6")


class _LD(ctypes.c_longdouble):
    """Subclass: ctypes returns it without converting to a Python float."""


def _ld_from_tagged(v) -> _LD:
    m, se = fp.ld_bits(v)
    raw = m.to_bytes(8, "little") + se.to_bytes(2, "little") + bytes(6)
    return _LD.from_buffer_copy(raw)


def _tagged_from_ld(x: _LD):
    raw = bytes(x)
    m = int.from_bytes(raw[0:8], "little")
    se = int.from_bytes(raw[8:10], "little")
    sign, e = se >> 15, se & 0x7FFF
    if e == 0x7FFF:
        return ("inf", sign) if m == 1 << 63 else NAN
    if e == 0:
        return fin(sign, Fraction(m) * Fraction(2) ** (-16382 - 63))
    return fin(sign, Fraction(m) * Fraction(2) ** (e - 16383 - 63))


def _float_value(x: float):
    if x != x:
        return NAN
    if x in (float("inf"), float("-inf")):
        return ("inf", 1 if x < 0 else 0)
    return fin(1 if str(x).startswith("-") else 0, abs(Fraction(x)))


def _py_float(a) -> float:
    if a[0] == "nan":
        return float("nan")
    if a[0] == "inf":
        return float("-inf") if a[1] else float("inf")
    v = float(fp.value_of(a))
    return -0.0 if (a[1] and v == 0) else v


def glibc_eval(name: str, f: Fmt, *args):
    if f is LDOUBLE:
        fn = getattr(_libm, name + "l")
        fn.argtypes, fn.restype = [_LD] * len(args), _LD
        return _tagged_from_ld(fn(*[_ld_from_tagged(a) for a in args]))
    ctype = ctypes.c_float if f is FLOAT else ctypes.c_double
    fn = getattr(_libm, name + ("f" if f is FLOAT else ""))
    fn.argtypes, fn.restype = [ctype] * len(args), ctype
    return _float_value(fn(*[_py_float(a) for a in args]))


def cross_check(name, f, a, lo, hi, b=None):
    g = glibc_eval(name, f, a) if b is None else glibc_eval(name, f, a, b)
    if lo[0] != "fin" or g[0] != "fin":
        if not (g[0] == lo[0] or g[0] == hi[0] or (lo[0] == "fin" and g[0] == "inf"
                                                  and hi[0] == "inf")):
            raise SystemExit(f"oracle/glibc disagree: {name} {f.name} {a} {b}: "
                             f"oracle {lo} {hi}, glibc {g}")
        return
    gv, lv = fp.value_of(g), fp.value_of(lo)
    hv = fp.value_of(hi) if hi[0] == "fin" else lv
    ulp = f.ulp_at(max(abs(lv), abs(hv)) or f.min_sub)
    if not (min(lv, hv) - CROSS_ULPS * ulp <= gv <= max(lv, hv) + CROSS_ULPS * ulp):
        raise SystemExit(f"oracle/glibc disagree by more than {CROSS_ULPS} ulp: {name} "
                         f"{f.name} x={fp.value_of(a)} b={b}: oracle {lv}..{hv}, "
                         f"glibc {gv}")


def pi_multiple(sr, f):
    """Neighbours of sign * k * pi/4 (a special result that is not representable)."""
    _, k, sign = sr
    v = PI_FRAC * k / 4
    return fp.neighbours(-v if sign else v, PI_ERR * k, f)


def unary_case(name, f, a):
    sr = special_result(name, a)
    if sr is not None and sr[0] == "pim":
        lo, hi = pi_multiple(sr, f)
    elif sr is not None:
        r = round_nearest(sr, f) if sr[0] == "fin" else sr
        lo = hi = r
    else:
        v, err, exact = oracle(name, fp.value_of(a))
        try:
            lo, hi = fp.neighbours(v, err, f, exact)
        except ValueError as e:
            raise SystemExit(f"{name} {f.name} x={fp.value_of(a)} ({float(fp.value_of(a))!r}): "
                             f"{e}; value {float(v)!r}, err {float(err)!r}")
    cross_check(name, f, a, lo, hi)
    return Case(name.upper(), f, a, lo, hi)


def round_to(x: Fraction, f: Fmt):
    return round_nearest(from_frac(x), f)


def exp_family_args(name, f, rng):
    """Arguments for exp, exp2, expm1 in format f."""
    l2 = LN2
    big = f.emax + 1                      # log2 of the overflow threshold
    small = f.emin - f.prec               # log2 of half the least subnormal
    hi_x = big * (l2 if name != "exp2" else 1)
    lo_x = small * (l2 if name != "exp2" else 1)
    args = specials(f)
    args += [round_to(lo_x + (hi_x - lo_x) * Fraction(rng.random()), f) for _ in range(60)]
    args += [round_to(Fraction(rng.uniform(-30, 30)), f) for _ in range(40)]
    for _ in range(40):  # tiny arguments, both signs
        e = rng.randint(-f.prec - 20, -1)
        args.append(fin(rng.randrange(2), Fraction(rng.randrange(2 ** (f.prec - 1),
                                                                  2 ** f.prec))
                        * Fraction(2) ** (e - f.prec + 1)))
    # around the overflow and underflow thresholds
    for t in (hi_x, lo_x):
        base = round_to(t, f)
        for d in range(-3, 4):
            v = fp.value_of(base)
            args.append(round_to(v + d * f.ulp_at(abs(v)), f))
    # near reduction boundaries (k + 1/2) * ln(2)/64, and integers / halves for exp2
    for _ in range(15):
        k = rng.randint(-500, 500)
        step = (l2 if name != "exp2" else 1) / 64
        args.append(round_to((k + Fraction(1, 2)) * step, f))
    if name == "exp2":
        args += [fin(0, Fraction(n)) for n in (1, 2, 10, 63, 64, 100)]
        args += [fin(1, Fraction(n)) for n in (1, 2, 10, 63, 64, 100)]
        args += [round_to(Fraction(n, 2), f) for n in range(-9, 10, 2)]
        args += [fin(0, Fraction(f.emax)), fin(1, Fraction(-f.emin + f.prec - 1))]
    if name == "expm1":
        args += [round_to(Fraction(v), f) for v in (-50, -46, -45, -40, -20, 0.005,
                                                     -0.005, 0.0055, 50, 51)]
    return args


def log_family_args(name, f, rng):
    """Arguments for log, log2, log10, log1p in format f."""
    args = specials(f)
    args += [fin(1, Fraction(2)), fin(1, Fraction(1, 3) * 3)]
    for _ in range(60):        # log-uniform over the whole positive range
        args.append(random_in(f, rng) if rng.random() < 0.9 else random_in(f, rng, sub=True))
        args[-1] = fin(0, args[-1][2])
    one = Fraction(1)
    for k in range(1, 12):     # 1 +- k ulps and 1 +- 2^-j
        args.append(fin(0, one + k * f.ulp_at(one)))
        args.append(fin(0, one - k * f.ulp_at(one) / 2))
    for _ in range(25):
        j = rng.randint(1, f.prec + 4)
        args.append(round_to(one + rng.choice([-1, 1]) * Fraction(rng.random()) * Fraction(2) ** -j, f))
    args += [round_to(Fraction(rng.uniform(0.5, 2.0)), f) for _ in range(30)]
    args += [fin(0, Fraction(2) ** n) for n in (-1, 1, 2, 10, 63, 64, f.emax, f.emin)]
    max10 = {0: 10, 1: 22, 2: 27}[f.code]
    args += [fin(0, Fraction(10) ** n) for n in (1, 2, 3, max10)]
    args += [round_to(Fraction(10) ** n, f) for n in (-1, -3, max10 + 1)]
    # Two random points in every table interval [(j - 1/2)/64, (j + 1/2)/64] of the
    # log reduction: here e = 0 and the result is small, so errors in the table or the
    # series are largest relative to the result.
    for j in range(45, 92):
        for _ in range(2):
            args.append(round_to((j + Fraction(rng.random()) - Fraction(1, 2)) / 64, f))
    for j in (45, 63, 65, 90, 91):   # table points j/64 and halfway between them
        args.append(round_to(Fraction(j, 64), f))
        args.append(round_to(Fraction(2 * j + 1, 128), f))
    if name == "log1p":
        args += [fin(1, one), round_to(Fraction(-1) + f.ulp_at(Fraction(1, 2)), f),
                 fin(1, one + f.ulp_at(one))]
        for _ in range(40):
            e = rng.randint(-f.prec - 20, -1)
            args.append(fin(rng.randrange(2), Fraction(rng.randrange(2 ** (f.prec - 1),
                                                                      2 ** f.prec))
                            * Fraction(2) ** (e - f.prec + 1)))
        args += [round_to(Fraction(v), f) for v in (-0.9999, -0.5, -1 / 128, 1 / 128,
                                                     0.0078125001, 1e10, 1e30)]
    return args


# ---------------------------------------------------------------------------
# pow (C17 Annex F F.10.4.4)

def int_kind(y: Fraction) -> str:
    if y.denominator != 1:
        return "no"
    return "odd" if y.numerator % 2 else "even"


def iroot(n: int, k: int):
    """Exact integer k-th root of n >= 0, or None (integer Newton iteration; a float
    estimate has only 17 digits and cannot find large roots)."""
    if n < 2:
        return n
    x = 1 << (n.bit_length() // k + 1)          # above the root
    while True:
        y = ((k - 1) * x + n // x ** (k - 1)) // k
        if y >= x:
            break
        x = y
    return x if x ** k == n else None


def pow_special(a, b):
    """Annex F result for pow(a, b) when it is fixed without computing, else None."""
    if b[0] == "fin" and b[2] == 0:
        return fin(0, 1)
    if a[0] == "fin" and a[1] == 0 and a[2] == 1:
        return fin(0, 1)
    if a[0] == "nan" or b[0] == "nan":
        return NAN
    if b[0] == "inf":
        ax = None if a[0] == "inf" else a[2]
        if ax == 1:
            return fin(0, 1)                       # pow(-1, +-inf)
        small = ax is not None and ax < 1
        return POS_INF if small == (b[1] == 1) else fin(0, 0)
    y = fp.value_of(b)
    kind = int_kind(y)
    if a[0] == "fin" and a[2] == 0:
        if y < 0:
            return ("inf", a[1]) if kind == "odd" else POS_INF
        return a if kind == "odd" else fin(0, 0)
    if a[0] == "inf":
        if a[1] == 0:
            return fin(0, 0) if y < 0 else POS_INF
        if y < 0:
            return fin(1, 0) if kind == "odd" else fin(0, 0)
        return NEG_INF if kind == "odd" else POS_INF
    if a[1] == 1 and kind == "no":
        return NAN
    return None


def pow_oracle(x: Fraction, y: Fraction):
    """(value, err, exact) of x^y for finite x > 0, finite y != 0."""
    p, q = x.numerator, x.denominator             # x = p / 2^k
    k = q.bit_length() - 1
    if y.denominator == 1:
        n = y.numerator
        if p == 1 and q == 1:
            return Fraction(1), Fraction(0), True
        if p & (p - 1) == 0:                       # x is a power of two: 2^(e n)
            e = exponent_of(x) * n
            if e > 20000:
                return Fraction(2) ** 20000, Fraction(0), True
            if e < -20000:
                return Fraction(2) ** -20000, Fraction(0), True
            return Fraction(2) ** e, Fraction(0), True
        if abs(n) <= 64:
            return x ** n, Fraction(0), True
    j = y.denominator.bit_length() - 1             # y = n / 2^j
    if 1 <= j <= 4 and abs(y.numerator) <= 64 and k % (1 << j) == 0:
        r = iroot(p, 1 << j)
        if r is not None:
            root = Fraction(r, 1 << (k >> j))
            return root ** y.numerator, Fraction(0), True
    c = ctx(PREC + 30)
    t = c.multiply(dec_exact(y), c.ln(dec_exact(x)))
    if t > 12000:
        return Fraction(2) ** 20000, Fraction(0), False
    if t < -12000:
        return Fraction(2) ** -20000, Fraction(0), False
    v = Fraction(ctx(PREC).exp(t))
    return v, v * Fraction(1, 10 ** (PREC - 5)), False


def atan2_special(y, x):
    """Annex F F.10.1.4 result for atan2(y, x), or None to compute."""
    if y[0] == "nan" or x[0] == "nan":
        return NAN
    sy = y[1]
    if y[0] == "fin" and y[2] == 0:
        return ("pim", 4, sy) if x[1] else fin(sy, 0)      # +-pi for x < 0 or -0
    if x[0] == "fin" and x[2] == 0:
        return ("pim", 2, sy)
    if y[0] == "inf":
        if x[0] == "inf":
            return ("pim", 3 if x[1] else 1, sy)
        return ("pim", 2, sy)
    if x[0] == "inf":
        return ("pim", 4, sy) if x[1] else fin(sy, 0)
    return None


def atan2_oracle(y: Fraction, x: Fraction):
    v, e = atan_oracle(abs(y) / abs(x))
    if x < 0:
        v, e = PI_FRAC - v, e + PI_ERR
    return (-v if y < 0 else v), e


def hypot_special(x, y):
    if x[0] == "inf" or y[0] == "inf":
        return POS_INF                      # even if the other is a NaN
    if x[0] == "nan" or y[0] == "nan":
        return NAN
    return None


def hypot_oracle(x: Fraction, y: Fraction):
    s = x * x + y * y
    if s == 0:
        return Fraction(0), Fraction(0), True
    a, b = max(abs(x), abs(y)), min(abs(x), abs(y))
    if b != 0 and b < a * Fraction(2) ** -40:
        # a sqrt(1 + t^2) = a (1 + t^2/2 - t^4/8 + ...), the rest below a t^6; decimal
        # at PREC digits cannot separate sqrt(1 + 2^-298) from 1
        t = b / a
        return a * (1 + t * t / 2 - t ** 4 / 8), a * t ** 6, False
    p, k = s.numerator, s.denominator.bit_length() - 1
    if k % 2 == 0:
        r = iroot(p, 2)
        if r is not None:
            return Fraction(r, 1 << (k // 2)), Fraction(0), True
    v = Fraction(ctx(PREC).sqrt(dec_exact(s)))
    return v, v * Fraction(1, 10 ** (PREC - 5)), False


def binary_case(name, f, a, b):
    sr = {"pow": pow_special, "atan2": atan2_special, "hypot": hypot_special}[name](a, b)
    if sr is not None and sr[0] == "pim":
        lo, hi = pi_multiple(sr, f)
    elif sr is not None:
        lo = hi = round_nearest(sr, f) if sr[0] == "fin" else sr
    elif name == "hypot":
        v, err, exact = hypot_oracle(fp.value_of(a), fp.value_of(b))
        try:
            lo, hi = fp.neighbours(v, err, f, exact)
        except ValueError as e:
            raise SystemExit(f"hypot {f.name} x={fp.value_of(a)} y={fp.value_of(b)}: {e}")
    elif name == "atan2":
        v, err = atan2_oracle(fp.value_of(a), fp.value_of(b))
        try:
            lo, hi = fp.neighbours(v, err, f)
        except ValueError as e:
            raise SystemExit(f"atan2 {f.name} y={fp.value_of(a)} x={fp.value_of(b)}: {e}")
    else:
        x, y = fp.value_of(a), fp.value_of(b)
        neg = x < 0 and int_kind(y) == "odd"
        v, err, exact = pow_oracle(abs(x), y)
        try:
            lo, hi = fp.neighbours(-v if neg else v, err, f, exact)
        except ValueError as e:
            raise SystemExit(f"pow {f.name} x={x} y={y}: {e}")
    cross_check(name, f, a, lo, hi, b)
    return Case(name.upper(), f, a, lo, hi, b=b)


def pow_args(f, rng):
    one = Fraction(1)
    xs = [fin(0, 0), fin(1, 0), POS_INF, NEG_INF, NAN, fin(0, one), fin(1, one),
          fin(0, one / 2), fin(1, one / 2), fin(0, Fraction(2)), fin(1, Fraction(2)),
          fin(1, Fraction(3)), fin(0, f.max_finite), fin(0, f.min_sub)]
    big_even = Fraction(2) ** (f.prec + 1)
    big_odd = Fraction(2) ** (f.prec - 1) + 1
    ys = [fin(0, 0), fin(1, 0), POS_INF, NEG_INF, NAN, fin(0, one), fin(1, one),
          fin(0, Fraction(2)), fin(1, Fraction(2)), fin(0, Fraction(3)), fin(1, Fraction(3)),
          fin(0, one / 2), fin(1, one / 2), fin(0, Fraction(3, 2)), fin(0, big_even),
          fin(0, big_odd), fin(1, big_odd)]
    pairs = [(x, y) for x in xs for y in ys]
    lo_t, hi_t = f.emin - f.prec - 2, f.emax + 2
    for _ in range(120):          # random x > 0, y aimed at a result across the range
        x = fin(0, random_in(f, rng)[2])
        lx = float(exponent_of(x[2])) + float(x[2] / Fraction(2) ** exponent_of(x[2])) - 1
        if abs(lx) < 1e-3:
            continue
        t = rng.uniform(lo_t, hi_t)
        pairs.append((x, round_to(Fraction(t / lx), f)))
    for _ in range(30):           # x near 1, huge y
        k = rng.randint(1, 1000)
        x = round_to(one + rng.choice([1, -1]) * k * f.ulp_at(one) / 2, f)
        y = round_to(Fraction(rng.uniform(-1, 1)) * Fraction(2) ** (f.prec + rng.randint(0, 12)), f)
        pairs.append((x, y))
    for _ in range(40):           # integer y: exact results when representable
        x = round_to(Fraction(rng.uniform(0.5, 4.0)) * rng.choice([1, -1]), f)
        pairs.append((x, round_to(Fraction(rng.randint(-40, 40) or 1), f)))
    for _ in range(20):           # perfect squares and fourth powers with n/2, n/4
        r = rng.randint(2, 2 ** min(20, f.prec // 2 - 1))
        pairs.append((fin(0, Fraction(r * r)), round_to(Fraction(rng.choice([1, -1, 3, -3]), 2), f)))
        pairs.append((fin(0, Fraction(r ** 4)) if r ** 4 < 2 ** f.prec else fin(0, Fraction(r * r)),
                      round_to(Fraction(1, 4), f)))
    for n in (f.emax, f.emax + 1, f.emin, f.emin - 1, f.emin - f.prec + 1, f.emin - f.prec,
              f.emin - f.prec - 1):  # exact powers of two at the range edges
        pairs.append((fin(0, Fraction(2)), round_to(Fraction(n), f)))
    pairs.append((fin(1, Fraction(8)), round_to(Fraction(1, 3), f)))   # NaN: -8^(1/3)
    # x = -1 with |y| beyond 2^16000 (long double only reaches it): every such y is an
    # even integer, so the result is 1 (PR #13 review: a shortcut returned 0 or inf).
    for y in (fin(0, f.max_finite), fin(1, f.max_finite)):
        pairs.append((fin(1, one), y))
    if f is LDOUBLE:
        for sgn in (0, 1):
            pairs.append((fin(1, one), fin(sgn, Fraction(2) ** 16001)))
            pairs.append((round_to(one - f.ulp_at(one) / 2, f), fin(sgn, Fraction(2) ** 16001)))
    return pairs


def pi_half_convergents(limit: int):
    """Numerators p of continued-fraction convergents p/q of pi/2 with p < limit:
    integers very close to multiples of pi/2 (the hardest reductions)."""
    x = Fraction(PI_DEC) / 2
    h0, h1 = 0, 1
    k0, k1 = 1, 0
    out = []
    for _ in range(80):
        a = x.numerator // x.denominator
        h0, h1 = h1, a * h1 + h0
        k0, k1 = k1, a * k1 + k0
        if h1 >= limit:
            break
        out.append(h1)
        frac = x - a
        if frac == 0:
            break
        x = 1 / frac
    return out


def hard_reduction_args(f: Fmt, rng: random.Random, count: int):
    """x = M * 2^E with M a full-width significand that makes x * 2/pi nearly an
    integer: the best such M per exponent comes from the continued fraction of
    frac(2^E * 2/pi). These are the inputs whose reduction cancels the most bits."""
    two_over_pi = 2 / Fraction(PI_DEC)          # good to about 17,600 bits
    out = []
    for _ in range(count):
        e = rng.randint(1, f.emax - f.prec)
        alpha = (two_over_pi * Fraction(2) ** e) % 1
        x = alpha
        h0, h1, k0, k1 = 0, 1, 1, 0
        best = None
        for _ in range(200):
            a = x.numerator // x.denominator
            h0, h1 = h1, a * h1 + h0
            k0, k1 = k1, a * k1 + k0
            if k1 >= 2 ** f.prec:
                break
            if k1 >= 2 ** (f.prec - 1):
                best = k1
            frac = x - a
            if frac == 0:
                break
            x = 1 / frac
        if best is not None:
            out.append(fin(rng.randrange(2), Fraction(best) * Fraction(2) ** (e - 0)))
    return out


def trig_args(name, f, rng):
    args = specials(f)
    for _ in range(80):          # all magnitudes, both signs
        args.append(random_in(f, rng, emin=-30))
    args += [round_to(Fraction(rng.uniform(-10, 10)), f) for _ in range(40)]
    for _ in range(25):          # tiny
        e = rng.randint(-f.prec - 20, -31)
        args.append(fin(rng.randrange(2), Fraction(rng.randrange(2 ** (f.prec - 1), 2 ** f.prec))
                        * Fraction(2) ** (e - f.prec + 1)))
    pi2 = Fraction(PI_DEC) / 2
    for _ in range(25):          # near multiples of pi/2, small and huge k
        k = rng.choice([rng.randint(1, 100), rng.randint(1, 2 ** 40),
                        rng.randint(1, 2 ** (f.emax - 8))])
        base = round_to(k * pi2, f)
        if base[0] != "fin":
            continue
        v = fp.value_of(base)
        for d in (-1, 0, 1):
            args.append(round_to(v + d * f.ulp_at(abs(v)), f))
    args += hard_reduction_args(f, rng, 12)
    for p in pi_half_convergents(2 ** f.prec):
        args.append(fin(0, Fraction(p)))
        args.append(fin(1, Fraction(p)))
    for t in (Fraction(1, 128), Fraction(49, 64) + Fraction(1, 128), pi2 / 2):
        args.append(round_to(t, f))   # table edges and pi/4
    return args


def atrig_args(name, f, rng):
    one = Fraction(1)
    args = specials(f)
    if name == "atan":
        args += [random_in(f, rng) for _ in range(60)]
        args += [round_to(Fraction(rng.uniform(-4, 4)), f) for _ in range(40)]
        for j in range(0, 65, 4):
            args.append(round_to(Fraction(j, 64) + Fraction(1, 128), f))
            args.append(round_to(-Fraction(j, 64), f))
        # Two random points in every interval of the atan table, as for log: errors in
        # the table's low parts are largest relative to the result here.
        for j in range(1, 65):
            for _ in range(2):
                args.append(round_to((j + Fraction(rng.random()) - Fraction(1, 2)) / 64, f))
    else:
        args += [round_to(Fraction(rng.uniform(-1, 1)), f) for _ in range(60)]
        for k in range(1, 12):           # near +-1
            args.append(fin(rng.randrange(2), one - k * f.ulp_at(one) / 2))
        for _ in range(15):
            args.append(round_to(one - Fraction(2) ** -rng.randint(1, f.prec), f))
        args += [fin(0, one + f.ulp_at(one)), fin(1, Fraction(2)),
                 round_to(Fraction(7071067811865476, 10 ** 16), f)]   # near sqrt(1/2)
    for _ in range(25):                 # tiny
        e = rng.randint(-f.prec - 20, -31)
        args.append(fin(rng.randrange(2), Fraction(rng.randrange(2 ** (f.prec - 1), 2 ** f.prec))
                        * Fraction(2) ** (e - f.prec + 1)))
    return args


def atan2_args(f, rng):
    one = Fraction(1)
    vals = [fin(0, 0), fin(1, 0), POS_INF, NEG_INF, NAN, fin(0, one), fin(1, one),
            fin(0, f.min_sub), fin(1, f.max_finite)]
    pairs = [(y, x) for y in vals for x in vals]
    for _ in range(120):
        y = random_in(f, rng)
        x = random_in(f, rng) if rng.random() < 0.5 else \
            fin(rng.randrange(2), round_to(y[2] * Fraction(rng.uniform(0.01, 100)), f)[2])
        pairs.append((y, x))
    for _ in range(20):                 # subnormal operands
        pairs.append((random_in(f, rng, sub=True), random_in(f, rng, emax=f.emin + 100)))
        pairs.append((random_in(f, rng, emax=f.emin + 100), random_in(f, rng, sub=True)))
    for _ in range(10):                 # equal magnitudes: +-pi/4, +-3pi/4
        v = random_in(f, rng)
        pairs.append((v, fin(rng.randrange(2), v[2])))
    return pairs


def hyp_args(name, f, rng):
    l2 = LN2
    top = (f.emax + 1) * l2 + l2              # ln(2 * max): sinh/cosh overflow
    args = specials(f)
    args += [round_to(top * Fraction(rng.uniform(-1, 1)), f) for _ in range(60)]
    args += [round_to(Fraction(rng.uniform(-2, 2)), f) for _ in range(40)]
    for _ in range(25):
        e = rng.randint(-f.prec - 20, -31)
        args.append(fin(rng.randrange(2), Fraction(rng.randrange(2 ** (f.prec - 1), 2 ** f.prec))
                        * Fraction(2) ** (e - f.prec + 1)))
    base = round_to(top, f)
    v = fp.value_of(base)
    for d in range(-3, 4):
        args.append(round_to(v + d * f.ulp_at(v), f))
    args += [round_to(Fraction(t), f) for t in (0.005, 0.0051, 0.004, 25, 24.9, 25.1, 40,
                                                 39.9, 40.1, 20, 30, -22.5, 0.5, -1)]
    return args


def cbrt_args(f, rng):
    args = specials(f)
    args += [random_in(f, rng) for _ in range(80)]
    args += [random_in(f, rng, sub=True) for _ in range(15)]
    for _ in range(40):                       # exact cubes across the range
        k = rng.randint(1, 2 ** (f.prec // 3))
        j = rng.randint((f.emin + 10) // 3, (f.emax - f.prec) // 3)
        v = Fraction(k ** 3) * Fraction(2) ** (3 * j)
        args.append(fin(rng.randrange(2), v) if fp.is_representable(v, f) else round_to(v, f))
    args += [fin(0, Fraction(n)) for n in (8, 27, 64, 1000)] + [fin(1, Fraction(1, 8))]
    return args


def hypot_args(f, rng):
    one = Fraction(1)
    vals = [fin(0, 0), fin(1, 0), POS_INF, NEG_INF, NAN, fin(0, one), fin(1, one),
            fin(0, f.min_sub), fin(0, f.max_finite)]
    pairs = [(x, y) for x in vals for y in vals]
    for _ in range(100):
        x = random_in(f, rng)
        gap = rng.randint(-80, 80)
        y = round_to(x[2] * Fraction(rng.uniform(1, 2)) * Fraction(2) ** gap, f)
        if y[0] == "fin":                     # skip gaps that overflow the format
            pairs.append((x, fin(rng.randrange(2), y[2])))
    for a, b in ((3, 4), (5, 12), (8, 15), (20, 21), (119, 120)):   # exact results
        for _ in range(4):
            j = rng.randint(f.emin + 10, f.emax - 10)
            pairs.append((fin(rng.randrange(2), Fraction(a) * Fraction(2) ** j),
                          fin(rng.randrange(2), Fraction(b) * Fraction(2) ** j)))
    big = round_to(f.max_finite * Fraction(7, 10), f)
    pairs += [(big, big), (fin(0, f.max_finite), fin(0, f.max_finite))]
    for _ in range(20):
        pairs.append((random_in(f, rng, sub=True), random_in(f, rng, sub=True)))
    return pairs


def function_cases():
    cases = []
    for name in UNARY:
        for f in FORMATS:
            rng = random.Random(f"20261203-{name}-{f.name}")
            if name.startswith("exp"):
                args = exp_family_args(name, f, rng)
            elif name.startswith("log"):
                args = log_family_args(name, f, rng)
            elif name in ("asin", "acos", "atan"):
                args = atrig_args(name, f, rng)
            elif name in ("sinh", "cosh", "tanh"):
                args = hyp_args(name, f, rng)
            elif name == "cbrt":
                args = cbrt_args(f, rng)
            else:
                args = trig_args(name, f, rng)
            for a in args:
                cases.append(unary_case(name, f, a))
    for f in FORMATS:
        rng = random.Random(f"20261203-pow-{f.name}")
        for a, b in pow_args(f, rng):
            cases.append(binary_case("pow", f, a, b))
    for f in FORMATS:
        rng = random.Random(f"20261203-atan2-{f.name}")
        for a, b in atan2_args(f, rng):
            cases.append(binary_case("atan2", f, a, b))
    for f in FORMATS:
        rng = random.Random(f"20261203-hypot-{f.name}")
        for a, b in hypot_args(f, rng):
            cases.append(binary_case("hypot", f, a, b))
    return cases

# ---------------------------------------------------------------------------
# Output


def rust_value(v) -> str:
    m, se = fp.ld_bits(v)
    return f"(0x{m:016x}, 0x{se:04x})"


def emit(cases):
    out = []
    out.append("//! Expected results of the transcendental maths functions (D-018).")
    out.append("//! GENERATED by tests/sloplibc/gen/gen-math-transcendental.py: do not")
    out.append(f"//! edit by hand. {len(cases)} cases.")
    out.append("//!")
    out.append("//! Values are x87 extended bit patterns (significand, sign|exponent).")
    out.append("//! A result passes when it equals lo or hi bit for bit (lo == hi for")
    out.append("//! exact operations); a NaN lo means any NaN. n is the int argument")
    out.append("//! (ldexp/scalbn) or the expected exponent (frexp); out2 is modf's")
    out.append("//! integral part.")
    out.append("")
    out.append("// Generated: not every operation constant is named by the test.")
    out.append("#![allow(dead_code)]")
    out.append("")
    out.append("use sloplibc::math::{self, F80};")
    out.append("")
    for i, o in enumerate(OPS):
        out.append(f"pub const {o}: u8 = {i};")
    out.append(f"pub const FIRST_UNARY: u8 = {UNARY[0].upper()};")
    out.append(f"pub const FIRST_BINARY: u8 = {BINARY[0].upper()};")
    out.append("")
    out.append(f"pub static OP_NAMES: [&str; {len(OPS)}] = ["
               + ", ".join(f'"{o.lower()}"' for o in OPS) + "];")
    out.append("")
    out.append("/// Case types.")
    out.append("pub const FLOAT: u8 = 0;")
    out.append("pub const DOUBLE: u8 = 1;")
    out.append("pub const LDOUBLE: u8 = 2;")
    out.append("")
    out.append("/// An x87 extended bit pattern: (significand, sign-and-exponent word).")
    out.append("pub type Val = (u64, u16);")
    out.append("/// (op, type, n, a, b, lo, hi, out2)")
    out.append("pub type Case = (u8, u8, i32, Val, Val, Val, Val, Val);")
    out.append("")
    out.append("/// The float, double and extended version of a unary function.")
    out.append("pub type UnaryFn = (fn(f32) -> f32, fn(f64) -> f64, fn(F80) -> F80);")
    out.append("/// The same for a function of two arguments.")
    out.append("pub type BinaryFn = (fn(f32, f32) -> f32, fn(f64, f64) -> f64, fn(F80, F80) -> F80);")
    out.append("")
    out.append("/// Unary functions in op order from FIRST_UNARY.")
    out.append(f"pub static UNARY: [UnaryFn; {len(UNARY)}] = [")
    for u in UNARY:
        out.append(f"    (math::{u}f, math::{u}, math::{u}l),")
    out.append("];")
    out.append("")
    out.append("/// Binary functions in op order from FIRST_BINARY.")
    out.append(f"pub static BINARY: [BinaryFn; {len(BINARY)}] = [")
    for b in BINARY:
        out.append(f"    (math::{b}f, math::{b}, math::{b}l),")
    out.append("];")
    out.append("")
    out.append(f"pub static CASES: [Case; {len(cases)}] = [")
    for c in cases:
        out.append(f"    ({c.op}, {c.f.code}, {c.n}, {rust_value(c.a)}, {rust_value(c.b)}, "
                   f"{rust_value(c.lo)}, {rust_value(c.hi)}, {rust_value(c.out2)}),")
    out.append("];")
    return "\n".join(out) + "\n"


def main() -> int:
    rng = random.Random(20261203)
    cases = helper_cases(rng) + function_cases()
    sys.stdout.write(emit(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
