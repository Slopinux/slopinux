#ifndef SLOP_GRP_H
#define SLOP_GRP_H

#include <sys/types.h>

/*
 * A database file is limited to 1 MiB and a line to 4 KiB.
 * Group database entry (POSIX grp.h). The pointers refer to static storage that the
 * next group lookup overwrites; a passwd or shadow lookup does not invalidate them.
 * Slopinux is single-threaded (D-013).
 */
struct group {
    char *gr_name;
    char *gr_passwd;
    gid_t gr_gid;
    char **gr_mem;
};

/*
 * Look up an entry in /etc/group. Returns a pointer to static storage, or NULL.
 * NULL with errno unchanged means "no such group" (POSIX); set errno = 0 before the
 * call to tell it from a failure. A real failure sets errno: ENOENT for a missing
 * file, EINVAL for a malformed entry or an invalid name, EPERM for a file refused by
 * the trust check (effective uid 0, see <slopuserdb.h>), EOVERFLOW for an over-long
 * line, E2BIG for an over-large database, ENOMEM, EISDIR for a directory, or the
 * error from open/read/close. At most 256 members are accepted per entry.
 */
struct group *getgrnam(const char *name);
struct group *getgrgid(gid_t gid);

/*
 * Set the supplementary groups for `user`, always including `group`. The group
 * database must be present, root-owned, not group/other writable and have one link;
 * a missing or untrusted database fails with ENOENT or EPERM.
 */
int initgroups(const char *user, gid_t group);

#endif
