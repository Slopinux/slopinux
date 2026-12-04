#ifndef SLOP_USERDB_H
#define SLOP_USERDB_H

#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <sys/types.h>

/*
 * Path-taking variants used by the libc tests. The public getpwnam/getpwuid and
 * getgrnam/getgrgid functions call these with /etc/passwd and /etc/group; getspnam
 * uses /etc/shadow. The returned pointers are static and are invalidated by the next
 * lookup, exactly like the public functions.
 */
struct passwd *slop_getpwnam_file(const char *path, const char *name);
struct passwd *slop_getpwuid_file(const char *path, uid_t uid);
struct group *slop_getgrnam_file(const char *path, const char *name);
struct group *slop_getgrgid_file(const char *path, gid_t gid);
struct spwd *slop_getspnam_file(const char *path, const char *name);

#endif
