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
int db_write_atomic(const char *path, const char *data, size_t length, mode_t mode);
int db_lock(const char *root);
void db_unlock(void);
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
