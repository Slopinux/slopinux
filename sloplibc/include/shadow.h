#ifndef SLOP_SHADOW_H
#define SLOP_SHADOW_H

/*
 * A database file is limited to 1 MiB and a line to 4 KiB.
 * Shadow password entry (shadow.h). The pointers refer to static storage that the
 * next shadow lookup overwrites; a passwd or group lookup does not invalidate them.
 * Slopinux is single-threaded (D-013).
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
 * Look up an entry in /etc/shadow. Returns a pointer to static storage, or NULL.
 * NULL with errno unchanged means "no such entry"; set errno = 0 before the call to
 * tell it from a failure. A real failure sets errno: ENOENT for a missing file,
 * EINVAL for a malformed entry or an invalid name, EPERM for a file refused by the
 * trust check (effective uid 0: the file must also grant group and others no access,
 * see <slopuserdb.h>), EOVERFLOW for an over-long line, E2BIG for an over-large
 * database, ENOMEM, EISDIR for a directory, or the error from open/read/close.
 */
struct spwd *getspnam(const char *name);

#endif
