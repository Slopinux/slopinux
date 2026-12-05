/*
 * Journalled transactions (docs/SLOPPKG.md §7). The journal is written and fsynced
 * before anything changes; `commit` is appended once every new file is staged and
 * fsynced. Recovery rolls an uncommitted journal back and finishes a committed one.
 * Every finishing step is idempotent, so a crash during recovery is also recovered.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

#define JOURNAL "journal"
#define JOURNAL_MAGIC "sloppkg-journal 1\n"
#define STAGED_SUFFIX ".slpkg-new"

static const char *const op_names[] = {"mkdir", "put", "putnew", "delete", "rmdir",
                                       "dbput", "dbdelete"};

void sp_fault_point(void)
{
#ifdef SLOPPKG_FAULT_INJECTION
    static unsigned long count;
    const char *at = getenv("SLOPPKG_FAIL_AT");
    unsigned long limit;

    count++;
    if (at != NULL && sp_parse_decimal(at, strlen(at), 1000000UL, &limit) == 0 &&
        count == limit)
        _exit(99);
#endif
}

int sp_fsync_dir(int dirfd)
{
    if (fsync(dirfd) != 0 && errno != EINVAL)
        return -1;
    return 0;
}

int sp_txn_add(struct sp_txn *t, enum sp_jop op, const char *arg)
{
    if (t->n == t->cap) {
        size_t cap = t->cap == 0 ? 32 : t->cap * 2;
        struct sp_jline *grown = realloc(t->lines, cap * sizeof *grown);

        if (grown == NULL)
            return -1;
        t->lines = grown;
        t->cap = cap;
    }
    memset(&t->lines[t->n], 0, sizeof t->lines[t->n]);
    t->lines[t->n].op = op;
    t->lines[t->n].arg = strdup(arg);
    if (t->lines[t->n].arg == NULL)
        return -1;
    t->n++;
    return 0;
}

void sp_txn_free(struct sp_txn *t)
{
    size_t i;

    for (i = 0; i < t->n; i++)
        free(t->lines[i].arg);
    free(t->lines);
    memset(t, 0, sizeof *t);
}

static int write_new_file(int dirfd, const char *name, const void *data, size_t len,
                          char *err)
{
    int fd;

    if (unlinkat(dirfd, name, 0) != 0 && errno != ENOENT) {
        sp_err(err, "%s: %s", name, strerror(errno));
        return -1;
    }
    fd = openat(dirfd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        sp_err(err, "%s: %s", name, strerror(errno));
        return -1;
    }
    if (fchmod(fd, 0644) != 0 || sp_write_full(fd, data, len) != 0 || fsync(fd) != 0) {
        sp_err(err, "%s: %s", name, strerror(errno));
        (void)close(fd);
        return -1;
    }
    if (close(fd) != 0 || sp_fsync_dir(dirfd) != 0) {
        sp_err(err, "%s: %s", name, strerror(errno));
        return -1;
    }
    return 0;
}

int sp_db_stage(struct sp_db *db, int dirfd, const char *name, const void *data,
                size_t len, char *err)
{
    char staged[SP_NAME_MAX + 32];

    (void)db;
    (void)snprintf(staged, sizeof staged, "%s" STAGED_SUFFIX, name);
    if (write_new_file(dirfd, staged, data, len, err) != 0)
        return -1;
    sp_fault_point();
    return 0;
}

int sp_db_stage_created(struct sp_db *db, char **paths, size_t n, char *err)
{
    struct sp_buf text = {0};
    size_t i;
    int rc;

    if (sp_buf_append(&text, "", 0) != 0) {
        sp_err(err, "out of memory");
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (sp_buf_appends(&text, paths[i]) != 0 || sp_buf_appends(&text, "\n") != 0) {
            sp_buf_free(&text);
            sp_err(err, "out of memory");
            return -1;
        }
    }
    rc = sp_db_stage(db, db->dbfd, "created-dirs", text.data, text.len, err);
    sp_buf_free(&text);
    return rc;
}

int sp_txn_begin(struct sp_db *db, const struct sp_txn *t, char *err)
{
    struct sp_buf text = {0};
    size_t i;
    int rc;

    if (sp_buf_appends(&text, JOURNAL_MAGIC) != 0 ||
        sp_buf_appendf(&text, "begin %s %s\n", t->kind, t->name) != 0)
        goto oom;
    for (i = 0; i < t->n; i++) {
        const struct sp_jline *l = &t->lines[i];

        if (l->op == SP_J_MKDIR) {
            if (sp_buf_appendf(&text, "mkdir %04o %lu %lu ", l->mode, l->uid, l->gid) != 0)
                goto oom;
        } else if (sp_buf_appendf(&text, "%s ", op_names[l->op]) != 0) {
            goto oom;
        }
        if (sp_buf_appends(&text, l->arg) != 0 || sp_buf_appends(&text, "\n") != 0)
            goto oom;
    }
    {
        struct stat st;

        if (fstatat(db->dbfd, JOURNAL, &st, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT) {
            sp_err(err, "a journal already exists");
            sp_buf_free(&text);
            return -1;
        }
    }
    rc = write_new_file(db->dbfd, JOURNAL, text.data, text.len, err);
    sp_buf_free(&text);
    if (rc == 0)
        sp_fault_point();
    return rc;
oom:
    sp_buf_free(&text);
    sp_err(err, "out of memory");
    return -1;
}

int sp_txn_commit(struct sp_db *db, char *err)
{
    int fd = openat(db->dbfd, JOURNAL, O_WRONLY | O_APPEND | O_NOFOLLOW | O_CLOEXEC);

    if (fd < 0 || sp_write_full(fd, "commit\n", 7) != 0 || fsync(fd) != 0) {
        sp_err(err, "journal: %s", strerror(errno));
        if (fd >= 0)
            (void)close(fd);
        return -1;
    }
    if (close(fd) != 0) {
        sp_err(err, "journal: %s", strerror(errno));
        return -1;
    }
    sp_fault_point();
    return 0;
}

/* Rename or remove at a package path. ENOENT anywhere on the way means "already done". */
static int path_op(struct sp_db *db, const struct sp_jline *l, int rollback, char *err)
{
    char staged[SP_COMPONENT_MAX + 16];
    const char *base;
    int dir = sp_tree_parent(db->rootfd, l->arg, &base);
    int rc = 0;

    if (dir < 0) {
        if (errno == ENOENT)
            return 0;
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        return -1;
    }
    (void)snprintf(staged, sizeof staged, "%s" STAGED_SUFFIX, base);
    switch (l->op) {
    case SP_J_PUT:
    case SP_J_PUTNEW:
        if (rollback) {
            if (unlinkat(dir, staged, 0) != 0 && errno != ENOENT)
                rc = -1;
        } else {
            char target[SP_COMPONENT_MAX + 16];
            struct stat st;

            (void)snprintf(target, sizeof target, "%s%s", base,
                           l->op == SP_J_PUTNEW ? ".slpkgnew" : "");
            if (fstatat(dir, staged, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
                renameat(dir, staged, dir, target) != 0)
                rc = -1;
        }
        break;
    case SP_J_DELETE:
        if (!rollback && unlinkat(dir, base, 0) != 0 && errno != ENOENT)
            rc = -1;
        break;
    case SP_J_RMDIR:
        if (!rollback && unlinkat(dir, base, AT_REMOVEDIR) != 0 && errno != ENOENT &&
            errno != ENOTEMPTY && errno != EEXIST)
            rc = -1;
        break;
    case SP_J_MKDIR:
        if (rollback && unlinkat(dir, base, AT_REMOVEDIR) != 0 && errno != ENOENT &&
            errno != ENOTEMPTY && errno != EEXIST)
            rc = -1;
        break;
    default:
        break;
    }
    if (rc != 0)
        sp_err(err, "%s: %s", l->arg, strerror(errno));
    else if (sp_fsync_dir(dir) != 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        rc = -1;
    }
    (void)close(dir);
    return rc;
}

static int db_files(struct sp_db *db, const struct sp_txn *t, int rollback, char *err)
{
    char staged[SP_NAME_MAX + 32];
    size_t i;

    for (i = 0; i < t->n; i++) {
        const struct sp_jline *l = &t->lines[i];

        if (l->op != SP_J_DBPUT && l->op != SP_J_DBDELETE)
            continue;
        (void)snprintf(staged, sizeof staged, "%s" STAGED_SUFFIX, l->arg);
        if (rollback || l->op == SP_J_DBDELETE) {
            if (unlinkat(db->installedfd, staged, 0) != 0 && errno != ENOENT)
                goto fail;
            if (!rollback && unlinkat(db->installedfd, l->arg, 0) != 0 && errno != ENOENT)
                goto fail;
        } else {
            struct stat st;

            if (fstatat(db->installedfd, staged, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
                renameat(db->installedfd, staged, db->installedfd, l->arg) != 0)
                goto fail;
        }
    }
    if (rollback) {
        if (unlinkat(db->dbfd, "created-dirs" STAGED_SUFFIX, 0) != 0 && errno != ENOENT)
            goto fail;
    } else {
        struct stat st;

        if (fstatat(db->dbfd, "created-dirs" STAGED_SUFFIX, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
            renameat(db->dbfd, "created-dirs" STAGED_SUFFIX, db->dbfd, "created-dirs") != 0)
            goto fail;
    }
    if (sp_fsync_dir(db->installedfd) != 0 || sp_fsync_dir(db->dbfd) != 0)
        goto fail;
    return 0;
fail:
    sp_err(err, "database: %s", strerror(errno));
    return -1;
}

static int end_journal(struct sp_db *db, char *err)
{
    if ((unlinkat(db->dbfd, JOURNAL, 0) != 0 && errno != ENOENT) ||
        sp_fsync_dir(db->dbfd) != 0) {
        sp_err(err, "journal: %s", strerror(errno));
        return -1;
    }
    return 0;
}

int sp_txn_finish(struct sp_db *db, const struct sp_txn *t, char *err)
{
    size_t i;

    for (i = 0; i < t->n; i++) {
        enum sp_jop op = t->lines[i].op;

        if (op == SP_J_PUT || op == SP_J_PUTNEW || op == SP_J_DELETE || op == SP_J_RMDIR) {
            if (path_op(db, &t->lines[i], 0, err) != 0)
                return -1;
            sp_fault_point();
        }
    }
    if (db_files(db, t, 0, err) != 0)
        return -1;
    sp_fault_point();
    return end_journal(db, err);
}

int sp_txn_rollback(struct sp_db *db, const struct sp_txn *t, char *err)
{
    size_t i;

    for (i = 0; i < t->n; i++) {
        enum sp_jop op = t->lines[i].op;

        if ((op == SP_J_PUT || op == SP_J_PUTNEW) && path_op(db, &t->lines[i], 1, err) != 0)
            return -1;
    }
    /* New directories, deepest (last created) first. */
    for (i = t->n; i > 0; i--)
        if (t->lines[i - 1].op == SP_J_MKDIR && path_op(db, &t->lines[i - 1], 1, err) != 0)
            return -1;
    if (db_files(db, t, 1, err) != 0)
        return -1;
    return end_journal(db, err);
}

/* Parse a journal. Returns 0 and sets *committed, or -1 for a damaged journal. */
static int parse_journal(char *text, size_t len, struct sp_txn *t, int *committed)
{
    char *p = text;
    char *end = text + len;
    int line = 0;

    *committed = 0;
    if (len < sizeof JOURNAL_MAGIC - 1 ||
        memcmp(text, JOURNAL_MAGIC, sizeof JOURNAL_MAGIC - 1) != 0)
        return -1;
    p += sizeof JOURNAL_MAGIC - 1;
    while (p < end) {
        char *nl = memchr(p, '\n', (size_t)(end - p));
        char *arg;
        size_t k;

        if (nl == NULL)
            break; /* a torn last line: written before the commit, so it is ignored */
        *nl = '\0';
        line++;
        if (*committed)
            return -1; /* nothing may follow commit */
        if (strcmp(p, "commit") == 0) {
            *committed = 1;
        } else if (line == 1) {
            char *space;

            if (strncmp(p, "begin ", 6) != 0)
                return -1;
            arg = p + 6;
            space = strchr(arg, ' ');
            if (space == NULL || (size_t)(space - arg) >= sizeof t->kind ||
                !sp_name_valid(space + 1, strlen(space + 1)))
                return -1;
            memcpy(t->kind, arg, (size_t)(space - arg));
            t->kind[space - arg] = '\0';
            strcpy(t->name, space + 1);
        } else {
            for (k = 0; k < sizeof op_names / sizeof op_names[0]; k++) {
                size_t ol = strlen(op_names[k]);

                if (strncmp(p, op_names[k], ol) == 0 && p[ol] == ' ')
                    break;
            }
            if (k == sizeof op_names / sizeof op_names[0])
                return -1;
            arg = p + strlen(op_names[k]) + 1;
            if (k == SP_J_MKDIR) {
                /* mode uid gid path: only the path matters for recovery. */
                int fields;

                for (fields = 0; fields < 3; fields++) {
                    arg = strchr(arg, ' ');
                    if (arg == NULL)
                        return -1;
                    arg++;
                }
            }
            if (k == SP_J_DBPUT || k == SP_J_DBDELETE) {
                if (!sp_name_valid(arg, strlen(arg)))
                    return -1;
            } else if (sp_path_problem(arg, strlen(arg)) != NULL) {
                return -1;
            }
            if (sp_txn_add(t, (enum sp_jop)k, arg) != 0)
                return -1;
        }
        p = nl + 1;
    }
    return line >= 1 ? 0 : -1;
}

int sp_txn_recover(struct sp_db *db, const char **what, char *err)
{
    static char message[SP_ERR_SIZE];
    struct sp_buf text = {0};
    struct sp_txn t;
    int committed, rc;

    *what = NULL;
    memset(&t, 0, sizeof t);
    if (sp_db_read_file(db->dbfd, JOURNAL, 16UL * 1024UL * 1024UL, &text, err) != 0) {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    if (parse_journal(text.data, text.len, &t, &committed) != 0) {
        /* A journal torn inside its header changed nothing yet. */
        if (text.len < sizeof JOURNAL_MAGIC - 1 + 7 ||
            memchr(text.data + sizeof JOURNAL_MAGIC - 1, '\n',
                   text.len - (sizeof JOURNAL_MAGIC - 1)) == NULL) {
            sp_buf_free(&text);
            sp_txn_free(&t);
            if (end_journal(db, err) != 0)
                return -1;
            *what = "removed an empty interrupted journal";
            return 0;
        }
        sp_buf_free(&text);
        sp_txn_free(&t);
        sp_err(err, "var/lib/slop/pkg/journal is damaged; it needs manual repair");
        return -1;
    }
    sp_buf_free(&text);
    rc = committed ? sp_txn_finish(db, &t, err) : sp_txn_rollback(db, &t, err);
    if (rc == 0) {
        (void)snprintf(message, sizeof message, "%s an interrupted %s of %s",
                       committed ? "completed" : "rolled back", t.kind, t.name);
        *what = message;
    }
    sp_txn_free(&t);
    return rc;
}
