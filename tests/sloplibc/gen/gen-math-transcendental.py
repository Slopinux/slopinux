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
fmt_value = fp.fmt_value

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
UNARY = ["exp", "exp2", "expm1", "log", "log2", "log10", "log1p"]
OPS = HELPER_OPS + [u.upper() for u in UNARY]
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


def glibc_eval(name: str, f: Fmt, a):
    if f is LDOUBLE:
        fn = getattr(_libm, name + "l")
        fn.argtypes, fn.restype = [_LD], _LD
        return _tagged_from_ld(fn(_ld_from_tagged(a)))
    ctype = ctypes.c_float if f is FLOAT else ctypes.c_double
    fn = getattr(_libm, name + ("f" if f is FLOAT else ""))
    fn.argtypes, fn.restype = [ctype], ctype
    x = fp.value_of(a) if a[0] == "fin" else (float("nan") if a[0] == "nan" else
                                             (float("-inf") if a[1] else float("inf")))
    return _float_value(fn(float(x)))


def cross_check(name, f, a, lo, hi):
    g = glibc_eval(name, f, a)
    if lo[0] != "fin" or g[0] != "fin":
        if not (g[0] == lo[0] or g[0] == hi[0] or (lo[0] == "fin" and g[0] == "inf"
                                                  and hi[0] == "inf")):
            raise SystemExit(f"oracle/glibc disagree: {name} {f.name} {a}: "
                             f"oracle {lo} {hi}, glibc {g}")
        return
    gv, lv = fp.value_of(g), fp.value_of(lo)
    hv = fp.value_of(hi) if hi[0] == "fin" else lv
    ulp = f.ulp_at(max(abs(lv), abs(hv)) or f.min_sub)
    if not (min(lv, hv) - CROSS_ULPS * ulp <= gv <= max(lv, hv) + CROSS_ULPS * ulp):
        raise SystemExit(f"oracle/glibc disagree by more than {CROSS_ULPS} ulp: {name} "
                         f"{f.name} x={fp.value_of(a)}: oracle {lv}..{hv}, glibc {gv}")


def unary_case(name, f, a):
    sr = special_result(name, a)
    if sr is not None:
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


def function_cases():
    cases = []
    for name in UNARY:
        for f in FORMATS:
            rng = random.Random(f"20261203-{name}-{f.name}")
            args = exp_family_args(name, f, rng) if name.startswith("exp") else \
                log_family_args(name, f, rng)
            for a in args:
                cases.append(unary_case(name, f, a))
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
    out.append(f"#define MT_FIRST_UNARY MT_{UNARY[0].upper()}")
    out.append("")
    out.append("static const char *const mt_op_names[] = {"
               + ", ".join(f'"{o.lower()}"' for o in OPS) + "};")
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
    out.append("/* Unary functions in op order from MT_FIRST_UNARY (needs <math.h>). */")
    out.append("struct mt_unary_fn {")
    out.append("    float (*f)(float);")
    out.append("    double (*d)(double);")
    out.append("    long double (*l)(long double);")
    out.append("};")
    out.append("")
    out.append("static const struct mt_unary_fn mt_unary[] = {")
    for u in UNARY:
        out.append(f"    {{{u}f, {u}, {u}l}},")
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
    cases = helper_cases(rng) + function_cases()
    sys.stdout.write(emit(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
