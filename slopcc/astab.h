#ifndef SLOPCC_ASTAB_H
#define SLOPCC_ASTAB_H

/* slopas: one row of the instruction table (astab.c explains the columns). */
struct as_row {
    const char *name;
    const char *sizes;
    const char *ops;
    const char *enc;
};

extern const struct as_row as_rows[];
extern const unsigned as_nrows;

#endif
