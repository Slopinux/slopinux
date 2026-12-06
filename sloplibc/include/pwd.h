#ifndef SLOP_PWD_H
#define SLOP_PWD_H

#include <sys/types.h>

/*
 * A database file is limited to 1 MiB and a line to 4 KiB.
 * Password database entry (POSIX pwd.h). The pointers refer to static storage that
 * the next passwd lookup overwrites; a group or shadow lookup does not invalidate
 * them. Slopinux is single-threaded (D-013).
 */
struct passwd {
    char *pw_name;
    char *pw_passwd;
    uid_t pw_uid;
    gid_t pw_gid;
    char *pw_gecos;
    char *pw_dir;
    char *pw_shell;
};

/*
 * Look up an entry in /etc/passwd. Returns a pointer to static storage, or NULL.
 * As POSIX specifies, NULL with errno unchanged means the database was read and has
 * no such entry; portable callers set errno = 0 first and treat "NULL and errno still
 * 0" as "not found". A real failure sets errno: ENOENT for a missing file, EINVAL for
 * a malformed entry or an invalid name, EPERM for a file refused by the trust check
 * (effective uid 0, see <slopuserdb.h>), EOVERFLOW for an over-long line, E2BIG for an
 * over-large database, ENOMEM, EISDIR for a directory, or the error from
 * open/read/close.
 */
struct passwd *getpwnam(const char *name);
struct passwd *getpwuid(uid_t uid);

#endif
