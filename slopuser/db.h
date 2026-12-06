#ifndef SLOPUSER_DB_H
#define SLOPUSER_DB_H

#include <stddef.h>
#include <sys/types.h>

struct text_file {
    char *data;
    size_t length;
    size_t capacity;
    mode_t mode;
    int exists;
};

int db_read(const char *path, struct text_file *file);
/* Replace `path` with `data`: a temporary file in the same directory, full write,
 * fsync, rename, fsync of the directory. No content check; the edit functions below
 * validate every new passwd/group/shadow file with the libc parser before calling it.
 * When only the directory fsync fails, the file is replaced and db_strerror() says so. */
int db_write_atomic(const char *path, const char *data, size_t length, mode_t mode);
/* strerror(), except that the EINVAL of a refused (invalid) database write is
 * explained as "refusing to write an invalid database: FILE:LINE: REASON" and the
 * ETIMEDOUT of a lock that stayed busy names the lock. */
const char *db_strerror(int error);
/* What db_lock() repaired before returning (D-083). */
struct db_recovery {
    unsigned long published; /* staged files of an interrupted change published now */
    int record_removed;      /* an intent record was found and removed */
    unsigned long removed;   /* stale temporary files removed */
};

/* Take the exclusive slopuser lock in `root`, waiting at most 10 seconds (ETIMEDOUT),
 * defer the blockable termination and job-control signals until db_unlock(), finish
 * an interrupted multi-file change and remove the temporary files an edit killed
 * earlier left behind (D-083).
 * `recovery` may be NULL. */
int db_lock(const char *root, struct db_recovery *recovery);
/* A shared lock for a read-only check, so a running edit is not reported as an
 * interrupted one. No lock file means no edit ever ran: 0 without a lock. */
int db_lock_shared(const char *root);
void db_unlock(void);
/* Report the files an interrupted edit left in `root` (call with a lock held). Returns
 * the number reported, or -1. */
typedef void (*db_leftover_fn)(void *context, const char *path, const char *reason);
long db_check_leftovers(const char *root, db_leftover_fn report, void *context);
int db_etc_path(char *out, size_t size, const char *root, const char *name);

int db_user_exists(const char *root, const char *name);
int db_group_exists(const char *root, const char *name);
int db_add_user(const char *root, const char *name, uid_t uid, gid_t gid,
                const char *gecos, const char *home, const char *shell);
int db_del_user(const char *root, const char *name);
int db_add_group(const char *root, const char *name, gid_t gid);
int db_del_group(const char *root, const char *name);
int db_set_shadow(const char *root, const char *name, const char *hash);
int db_lock_user(const char *root, const char *name);
int db_unlock_user(const char *root, const char *name);
int db_next_uid(const char *root, uid_t *uid);
int db_next_gid(const char *root, gid_t *gid);
int db_group_gid(const char *root, const char *name, gid_t *gid);

#endif
