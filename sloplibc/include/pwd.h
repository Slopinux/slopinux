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
 * Look up an entry in /etc/passwd. Returns a pointer to static storage, or NULL with
 * errno set: ENOENT for no match or a missing file, EINVAL for a malformed entry,
 * EOVERFLOW for an over-long line, E2BIG for an over-large database, ENOMEM,
 * EISDIR for a directory, or the error from open/read/close.
 */
struct passwd *getpwnam(const char *name);
struct passwd *getpwuid(uid_t uid);

#endif
