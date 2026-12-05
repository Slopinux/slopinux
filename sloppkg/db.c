/*
 * The package database below ROOT/var/lib/slop/pkg (docs/SLOPPKG.md §7): the lock,
 * the installed manifests and created-dirs. Database files are our own output but are
 * still parsed strictly and checked for a safe owner and mode before they are trusted.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

#define DB_DIR "var/lib/slop/pkg"

static int safe_owner_mode(const struct stat *st)
{
    return (st->st_uid == 0 || st->st_uid == geteuid()) && (st->st_mode & 022) == 0;
}

/* Read a database file `name` in `dirfd` (at most `max` bytes). ENOENT is returned
 * as -1 with errno set and no message, so callers can treat it as empty. */
int sp_db_read_file(int dirfd, const char *name, size_t max, struct sp_buf *out,
                        char *err)
{
    struct stat st;
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);

    if (fd < 0) {
        if (errno != ENOENT)
            sp_err(err, "database file %s: %s", name, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || !safe_owner_mode(&st) ||
        (unsigned long)st.st_size > max) {
        sp_err(err, "database file %s: not a regular file with a safe owner, mode and size",
               name);
        (void)close(fd);
        errno = EINVAL;
        return -1;
    }
    out->len = 0;
    if (sp_buf_append(out, "", 0) != 0) {
        (void)close(fd);
        sp_err(err, "out of memory");
        return -1;
    }
    for (;;) {
        char chunk[4096];
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 || (n > 0 && out->len + (size_t)n > max) ||
            (n > 0 && sp_buf_append(out, chunk, (size_t)n) != 0)) {
            sp_err(err, "database file %s: read failed", name);
            (void)close(fd);
            errno = EIO;
            return -1;
        }
        if (n == 0)
            break;
    }
    (void)close(fd);
    return 0;
}

static int load_installed(struct sp_db *db, char *err)
{
    struct dirent *entry;
    struct sp_buf data = {0};
    DIR *listing;
    int fd = openat(db->installedfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd < 0 || (listing = fdopendir(fd)) == NULL) {
        sp_err(err, "database: %s", strerror(errno));
        if (fd >= 0)
            (void)close(fd);
        return -1;
    }
    errno = 0;
    while ((entry = readdir(listing)) != NULL) {
        const char *name = entry->d_name;
        size_t len = strlen(name);
        struct sp_installed *grown;
        struct sp_manifest m;
        char why[SP_ERR_SIZE];
        size_t i;

        if (name[0] == '.' || (len > 10 && strcmp(name + len - 10, ".slpkg-new") == 0))
            continue;
        if (!sp_name_valid(name, len)) {
            sp_err(err, "database: unexpected file installed/%s", name);
            goto fail;
        }
        if (sp_db_read_file(db->installedfd, name, SP_MANIFEST_MAX, &data, err) != 0)
            goto fail;
        if (sp_manifest_parse(data.data, data.len, &m, why) != 0) {
            sp_err(err, "database: installed/%s: %s", name, why);
            goto fail;
        }
        if (strcmp(m.name, name) != 0) {
            sp_err(err, "database: installed/%s holds package %s", name, m.name);
            sp_manifest_free(&m);
            goto fail;
        }
        grown = realloc(db->pkgs, (db->npkgs + 1) * sizeof *grown);
        if (grown == NULL) {
            sp_manifest_free(&m);
            sp_err(err, "out of memory");
            goto fail;
        }
        db->pkgs = grown;
        /* Keep the array sorted by name. */
        for (i = db->npkgs; i > 0 && strcmp(db->pkgs[i - 1].manifest.name, m.name) > 0; i--)
            db->pkgs[i] = db->pkgs[i - 1];
        db->pkgs[i].manifest = m;
        db->npkgs++;
        errno = 0;
    }
    if (errno != 0) {
        sp_err(err, "database: %s", strerror(errno));
        goto fail;
    }
    sp_buf_free(&data);
    (void)closedir(listing);
    return 0;
fail:
    sp_buf_free(&data);
    (void)closedir(listing);
    return -1;
}

static void free_list(char **list, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        free(list[i]);
    free(list);
}

static int load_created(struct sp_db *db, char *err)
{
    struct sp_buf data = {0};
    char **list;
    char *p;
    size_t lines = 0, n = 0;

    if (sp_db_read_file(db->dbfd, "created-dirs", SP_MANIFEST_MAX * 8UL, &data, err) != 0) {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    if (data.len > 0 && data.data[data.len - 1] != '\n') {
        sp_err(err, "database: created-dirs has no final newline");
        sp_buf_free(&data);
        return -1;
    }
    for (p = data.data; *p != '\0'; p++)
        if (*p == '\n')
            lines++;
    list = calloc(lines + 1, sizeof *list);
    if (list == NULL) {
        sp_buf_free(&data);
        sp_err(err, "out of memory");
        return -1;
    }
    p = data.data;
    while (*p != '\0' && n < lines) {
        char *nl = strchr(p, '\n');
        size_t len;
        char *copy;

        if (nl == NULL) /* cannot happen: the final newline was checked above */
            break;
        len = (size_t)(nl - p);
        *nl = '\0';
        if (sp_path_problem(p, len) != NULL || (n > 0 && strcmp(list[n - 1], p) >= 0)) {
            sp_err(err, "database: created-dirs line %lu is invalid or out of order",
                   (unsigned long)(n + 1));
            goto fail;
        }
        copy = malloc(len + 1);
        if (copy == NULL) {
            sp_err(err, "out of memory");
            goto fail;
        }
        memcpy(copy, p, len + 1);
        list[n++] = copy;
        p = nl + 1;
    }
    sp_buf_free(&data);
    db->created = list;
    db->ncreated = n;
    return 0;
fail:
    sp_buf_free(&data);
    free_list(list, n);
    return -1;
}

static int check_dir(int fd, const char *what, char *err)
{
    struct stat st;

    if (fstat(fd, &st) != 0 || !safe_owner_mode(&st)) {
        sp_err(err, "%s: unsafe owner or mode", what);
        return -1;
    }
    return 0;
}

int sp_db_open(const char *root, int mode, struct sp_db *db, char *err)
{
    memset(db, 0, sizeof *db);
    db->root = root;
    db->dbfd = db->installedfd = db->lockfd = -1;
    db->rootfd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (db->rootfd < 0) {
        sp_err(err, "%s: %s", root, strerror(errno));
        return -1;
    }
    db->dbfd = sp_tree_open_dir(db->rootfd, DB_DIR, mode == SP_DB_WRITE, err);
    if (db->dbfd < 0) {
        if (mode == SP_DB_READ && errno == ENOENT)
            return 0; /* no database: nothing is installed */
        goto fail;
    }
    if (check_dir(db->dbfd, DB_DIR, err) != 0)
        goto fail;
    db->installedfd = sp_tree_open_dir(db->dbfd, "installed", mode == SP_DB_WRITE, err);
    if (db->installedfd < 0) {
        if (mode == SP_DB_READ && errno == ENOENT) {
            (void)close(db->dbfd);
            db->dbfd = -1;
            return 0;
        }
        goto fail;
    }
    if (check_dir(db->installedfd, DB_DIR "/installed", err) != 0)
        goto fail;

    if (mode == SP_DB_WRITE) {
        const char *what = NULL;
        int cache = sp_tree_open_dir(db->dbfd, "cache", 1, err);

        if (cache < 0)
            goto fail;
        (void)close(cache);

        db->lockfd = openat(db->dbfd, "lock",
                            O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0644);
        if (db->lockfd < 0) {
            sp_err(err, "%s/lock: %s", DB_DIR, strerror(errno));
            goto fail;
        }
        if (flock(db->lockfd, LOCK_EX | LOCK_NB) != 0) {
            sp_err(err, errno == EWOULDBLOCK ? "another sloppkg is running (%s/lock)"
                                             : "%s/lock: cannot lock", DB_DIR);
            goto fail;
        }
        if (sp_txn_recover(db, &what, err) != 0)
            goto fail;
        if (what != NULL)
            fprintf(stderr, "sloppkg: %s\n", what);
    } else {
        db->lockfd = openat(db->dbfd, "lock", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (db->lockfd >= 0 && flock(db->lockfd, LOCK_SH | LOCK_NB) != 0) {
            sp_err(err, "another sloppkg is running (%s/lock)", DB_DIR);
            goto fail;
        }
    }
    if (load_installed(db, err) != 0 || load_created(db, err) != 0)
        goto fail;
    return 0;
fail:
    sp_db_close(db);
    return -1;
}

void sp_db_close(struct sp_db *db)
{
    size_t i;

    for (i = 0; i < db->npkgs; i++)
        sp_manifest_free(&db->pkgs[i].manifest);
    free(db->pkgs);
    for (i = 0; i < db->ncreated; i++)
        free(db->created[i]);
    free(db->created);
    if (db->lockfd >= 0)
        (void)close(db->lockfd);
    if (db->installedfd >= 0)
        (void)close(db->installedfd);
    if (db->dbfd >= 0)
        (void)close(db->dbfd);
    if (db->rootfd >= 0)
        (void)close(db->rootfd);
    memset(db, 0, sizeof *db);
    db->rootfd = db->dbfd = db->installedfd = db->lockfd = -1;
}

int sp_db_reload(struct sp_db *db, char *err)
{
    size_t i;

    for (i = 0; i < db->npkgs; i++)
        sp_manifest_free(&db->pkgs[i].manifest);
    free(db->pkgs);
    for (i = 0; i < db->ncreated; i++)
        free(db->created[i]);
    free(db->created);
    db->pkgs = NULL;
    db->npkgs = 0;
    db->created = NULL;
    db->ncreated = 0;
    return load_installed(db, err) == 0 && load_created(db, err) == 0 ? 0 : -1;
}

const struct sp_installed *sp_db_find(const struct sp_db *db, const char *name)
{
    size_t i;

    for (i = 0; i < db->npkgs; i++)
        if (strcmp(db->pkgs[i].manifest.name, name) == 0)
            return &db->pkgs[i];
    return NULL;
}

const struct sp_installed *sp_db_owner(const struct sp_db *db, const char *path,
                                       const char *skip, int files_only)
{
    size_t i;

    for (i = 0; i < db->npkgs; i++) {
        const struct sp_manifest *m = &db->pkgs[i].manifest;
        long at;

        if (skip != NULL && strcmp(m->name, skip) == 0)
            continue;
        at = sp_manifest_find(m, path, strlen(path));
        if (at >= 0 && (!files_only || m->entries[at].type != SP_ENTRY_DIR))
            return &db->pkgs[i];
    }
    return NULL;
}

int sp_db_created(const struct sp_db *db, const char *path)
{
    size_t lo = 0, hi = db->ncreated;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcmp(db->created[mid], path);

        if (c == 0)
            return 1;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

int sp_db_journal_pending(const struct sp_db *db)
{
    struct stat st;

    return db->dbfd >= 0 && fstatat(db->dbfd, "journal", &st, AT_SYMLINK_NOFOLLOW) == 0;
}
