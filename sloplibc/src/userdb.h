#ifndef SLOP_USERDB_H
#define SLOP_USERDB_H

#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <stddef.h>
#include <sys/types.h>

/* Kept separate so worker cleanup does not pull in the database parsers. */
struct slop_userdb_buffers {
    char *passwd;
    char *group;
    char *shadow;
    size_t shadow_size;
};
extern _Thread_local struct slop_userdb_buffers slop_userdb_buffers;
void slop_shadow_free(char *data, size_t size);
void slop_userdb_thread_exit(void);

/*
 * Path-taking variants used by the libc tests. The public getpwnam/getpwuid and
 * getgrnam/getgrgid functions call these with /etc/passwd and /etc/group; getspnam
 * uses /etc/shadow. Each thread has one buffer per database, valid until the
 * next lookup in that database on that thread or thread exit. A name may
 * point into any of those buffers; the lookup copies it first.
 * Not found is NULL with errno unchanged, as for the public lookups (D-075).
 */
struct passwd *slop_getpwnam_file(const char *path, const char *name);
struct passwd *slop_getpwuid_file(const char *path, uid_t uid);
struct group *slop_getgrnam_file(const char *path, const char *name);
struct group *slop_getgrgid_file(const char *path, gid_t gid);
struct spwd *slop_getspnam_file(const char *path, const char *name);

/*
 * Build the supplementary group list for `user` from `path`, always including
 * `base`. Returns the count, or -1 with errno set (ENOENT if the file is missing).
 * A user in no group is not an error: the list is just `base`.
 * The list is bounded by `max`; exceeding it fails with E2BIG.
 */
int slop_getgrouplist_file(const char *path, const char *user, gid_t base,
                           gid_t *list, int max);
int slop_getgrouplist_checked_file(const char *path, const char *user, gid_t base,
                                   gid_t *list, int max);
int slop_initgroups_file(const char *path, const char *user, gid_t group);

#endif
