#ifndef SLOP_CTYPE_H
#define SLOP_CTYPE_H

/*
 * Character classification for the "C" locale only (ASCII, D-014). Arguments are
 * EOF (-1) or an unsigned char value, as in C17 7.4. Any other value is undefined in
 * the standard; Slopinux defines it: the is* functions return 0 and tolower/toupper
 * return the argument unchanged. The is* functions return 1 for true.
 */
int isalnum(int c);
int isalpha(int c);
int isblank(int c);
int iscntrl(int c);
int isdigit(int c);
int isgraph(int c);
int islower(int c);
int isprint(int c);
int ispunct(int c);
int isspace(int c);
int isupper(int c);
int isxdigit(int c);
int tolower(int c);
int toupper(int c);

#endif
