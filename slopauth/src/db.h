#ifndef SLOPAUTH_DB_H
#define SLOPAUTH_DB_H

/* What only this library uses of db.c. */

#include "slopauth.h"

struct text_file {
    char *data;
    size_t length;
    size_t capacity;
    mode_t mode;
    int exists;
};

int db_read(const char *path, struct text_file *file);
/* Replace `path` with `data`: a temporary file in the same directory, full write,
 * fsync, rename, fsync of the directory. No content check; the edit functions of
 * slopauth.h validate every new passwd/group/shadow file with the libc parser before
 * calling it. When only the directory fsync fails, the file is replaced and db_strerror() says so. */
int db_write_atomic(const char *path, const char *data, size_t length, mode_t mode);

int db_group_exists(const char *root, const char *name);
int db_group_gid(const char *root, const char *name, gid_t *gid);

#endif
