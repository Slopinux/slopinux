#ifndef SLOP_SLOPUSERDB_H
#define SLOP_SLOPUSERDB_H

#include <stddef.h>
#include <sys/types.h>

/*
 * Slopinux extensions to pwd.h, grp.h and shadow.h (D-077).
 *
 * The lookups never print. A program that wants to tell an administrator why a lookup
 * failed asks for the location of the failure after the lookup returned NULL with
 * errno set. The validator and the file check use the same line parser as the lookups,
 * so a file they accept is a file every lookup can read.
 */

#define SLOP_USERDB_PASSWD 1
#define SLOP_USERDB_GROUP 2
#define SLOP_USERDB_SHADOW 3

/*
 * Trusted mode (D-076). A process whose effective uid is 0 always reads passwd,
 * group and shadow in trusted mode: the opened file must be a regular file owned by
 * root, not writable by group or others, with one hard link, and shadow must grant
 * group and others no access at all. A refused file fails with EPERM. An unprivileged
 * process reads without these checks unless it calls this function once; `owner` is
 * then the uid the files must belong to. Privileged programs pass 0; test builds that
 * run unprivileged on scratch files they own pass geteuid(). With effective uid 0 any
 * other owner is refused (-1, EPERM) and root stays the owner, so a relaxed owner can
 * never apply to a privileged process. Trusted mode is process-wide and cannot
 * be turned off. Set it before starting dependent lookups. Returns 0.
 */
int slop_userdb_require_trusted(uid_t owner);

/*
 * Describe the last failed lookup, validation or check in this thread as
 * "PATH:LINE: REASON" for a malformed line (LINE is 1-based) or "PATH: REASON" for a
 * file that could not be used at all. Returns 0 and a NUL-terminated (possibly
 * truncated) text, or -1 with an empty buffer when the last call did not fail (a
 * successful lookup and a lookup that found nothing both clear the record).
 */
int slop_userdb_error(char *buffer, size_t size);

/* Called once per problem: `line` is 0 when the problem is not tied to one line. */
typedef void (*slop_userdb_report_fn)(void *context, const char *path,
                                      unsigned long line, const char *reason);

/*
 * Validate `length` bytes of a complete passwd, group or shadow file (`kind` is one
 * of SLOP_USERDB_*). Every line is checked, not only up to the first problem; each
 * problem is passed to `report` (which may be NULL) with `path` as the file name. The
 * first problem is also recorded for slop_userdb_error(). Returns the number of
 * problems (0 for a file every lookup accepts), or -1 with errno set (EINVAL for a bad
 * argument, ENOMEM).
 */
long slop_userdb_validate(int kind, const char *path, const char *data, size_t length,
                          slop_userdb_report_fn report, void *context);

/*
 * Read `path` exactly as the lookups do (same size limit, regular-file check and, in
 * trusted mode, the trust check) and validate it. A file that cannot be read or is refused counts as one
 * problem with line 0. Returns the number of problems, or -1 with errno set for a bad
 * argument or ENOMEM.
 */
long slop_userdb_check_file(int kind, const char *path,
                            slop_userdb_report_fn report, void *context);

/* Trusted membership snapshot, including base. Returns count or -1. */
int slop_getgrouplist_checked_file(const char *path, const char *user, gid_t base,
                                   gid_t *list, int max);

#endif
