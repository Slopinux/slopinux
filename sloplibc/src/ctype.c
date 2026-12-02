#include <ctype.h>

/*
 * "C" locale classification (C17 7.4.1, POSIX <ctype.h> for the POSIX locale), written
 * as range tests on ASCII codes. Bytes 128..255 and every out-of-range value, EOF
 * included, belong to no class.
 */

int isupper(int c)
{
    return c >= 'A' && c <= 'Z';
}

int islower(int c)
{
    return c >= 'a' && c <= 'z';
}

int isalpha(int c)
{
    return isupper(c) || islower(c);
}

int isdigit(int c)
{
    return c >= '0' && c <= '9';
}

int isalnum(int c)
{
    return isalpha(c) || isdigit(c);
}

int isxdigit(int c)
{
    return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int isblank(int c)
{
    return c == ' ' || c == '\t';
}

/* Space, \t \n \v \f \r. */
int isspace(int c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

/* 0..31 and DEL. */
int iscntrl(int c)
{
    return (c >= 0 && c <= 0x1f) || c == 0x7f;
}

/* Space through '~'. */
int isprint(int c)
{
    return c >= 0x20 && c <= 0x7e;
}

/* Printable except space. */
int isgraph(int c)
{
    return c >= 0x21 && c <= 0x7e;
}

int ispunct(int c)
{
    return isgraph(c) && !isalnum(c);
}

int tolower(int c)
{
    return isupper(c) ? c - 'A' + 'a' : c;
}

int toupper(int c)
{
    return islower(c) ? c - 'a' + 'A' : c;
}
