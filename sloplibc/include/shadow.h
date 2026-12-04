#ifndef SLOP_SHADOW_H
#define SLOP_SHADOW_H

/*
 * Shadow password entry (shadow.h). The pointers refer to static storage that the
 * next lookup overwrites; Slopinux is single-threaded (D-045).
 *
 * Numeric fields use -1 for an empty field, as in shadow(5). Slopinux parses values
 * up to 2147483647, the range used by the standard fields.
 */
struct spwd {
    char *sp_namp;
    char *sp_pwdp;
    long sp_lstchg;
    long sp_min;
    long sp_max;
    long sp_warn;
    long sp_inact;
    long sp_expire;
    long sp_flag;
};

/*
 * Look up an entry in /etc/shadow. Returns a pointer to static storage, or NULL with
 * errno set: ENOENT for no match or a missing file, EINVAL for a malformed entry,
 * EOVERFLOW for an over-long line, E2BIG for an over-large database, or the error
 * from open/read.
 */
struct spwd *getspnam(const char *name);

#endif
