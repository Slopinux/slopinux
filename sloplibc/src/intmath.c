/*
 * Integer arithmetic from <stdlib.h> (C17 7.22.6). As in C, the absolute value of the
 * most negative value, and division by zero or of the most negative value by -1, are
 * undefined: callers must not pass them.
 */

#include <stdlib.h>

int abs(int j)
{
    return j < 0 ? -j : j;
}

long labs(long j)
{
    return j < 0 ? -j : j;
}

long long llabs(long long j)
{
    return j < 0 ? -j : j;
}

/* C division truncates toward zero, so quot * denom + rem == numer. */
div_t div(int numer, int denom)
{
    div_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

ldiv_t ldiv(long numer, long denom)
{
    ldiv_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

lldiv_t lldiv(long long numer, long long denom)
{
    lldiv_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}
