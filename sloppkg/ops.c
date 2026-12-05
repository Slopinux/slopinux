/*
 * install, upgrade and remove (docs/SLOPPKG.md §7). Each operation is planned
 * completely (every check that can refuse it runs first), then carried out as one
 * journalled transaction (txn.c).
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

struct plan {
    struct sp_txn txn;
    const char **created;       /* the created-dirs list after the transaction */
    size_t ncreated;
    struct sp_buf notices;      /* lines printed after a successful transaction */
};

static void plan_free(struct plan *p)
{
    sp_txn_free(&p->txn);
    free(p->created);
    sp_buf_free(&p->notices);
}

static int plan_init(struct plan *p, const struct sp_db *db, const char *kind,
                     const char *name, size_t extra)
{
    memset(p, 0, sizeof *p);
    (void)snprintf(p->txn.kind, sizeof p->txn.kind, "%s", kind);
    (void)snprintf(p->txn.name, sizeof p->txn.name, "%s", name);
    p->created = calloc(db->ncreated + extra + 1, sizeof *p->created);
    if (p->created == NULL)
        return -1;
    memcpy(p->created, db->created, db->ncreated * sizeof *p->created);
    p->ncreated = db->ncreated;
    return sp_buf_append(&p->notices, "", 0);
}

static void created_add(struct plan *p, const char *path)
{
    size_t i = p->ncreated;

    while (i > 0 && strcmp(p->created[i - 1], path) > 0) {
        p->created[i] = p->created[i - 1];
        i--;
    }
    p->created[i] = path;
    p->ncreated++;
}

static void created_remove(struct plan *p, const char *path)
{
    size_t i;

    for (i = 0; i < p->ncreated; i++) {
        if (strcmp(p->created[i], path) == 0) {
            memmove(&p->created[i], &p->created[i + 1],
                    (p->ncreated - i - 1) * sizeof *p->created);
            p->ncreated--;
            return;
        }
    }
}

static int add(struct plan *p, enum sp_jop op, const char *arg, char *err)
{
    if (sp_txn_add(&p->txn, op, arg) != 0) {
        sp_err(err, "out of memory");
        return -1;
    }
    return 0;
}

/* 1 when the config file at `path` no longer has the content `sha256`. */
static int config_modified(const struct sp_db *db, const char *path,
                           const unsigned char sha256[32])
{
    unsigned char disk[32];

    if (sp_tree_hash(db->rootfd, path, disk) != 0)
        return errno != ENOENT;
    return memcmp(disk, sha256, 32) != 0;
}

/* Plan removal of `old`'s entries that `keep` (the new version, or NULL) does not list. */
static int plan_drop(struct plan *p, const struct sp_db *db, const struct sp_manifest *old,
                     const struct sp_manifest *keep, char *err)
{
    size_t i;

    for (i = old->nentries; i > 0; i--) {
        const struct sp_entry *e = &old->entries[i - 1];

        if (keep != NULL && sp_manifest_find(keep, e->path, strlen(e->path)) >= 0)
            continue;
        if (e->type == SP_ENTRY_DIR) {
            if (sp_db_owner(db, e->path, old->name, 0) == NULL && sp_db_created(db, e->path)) {
                if (add(p, SP_J_RMDIR, e->path, err) != 0)
                    return -1;
                created_remove(p, e->path);
            }
        } else if (e->type == SP_ENTRY_CONFIG && config_modified(db, e->path, e->sha256)) {
            if (sp_buf_appendf(&p->notices, "kept modified config file ") != 0 ||
                sp_buf_appends(&p->notices, e->path) != 0 ||
                sp_buf_appends(&p->notices, "\n") != 0) {
                sp_err(err, "out of memory");
                return -1;
            }
        } else if (add(p, SP_J_DELETE, e->path, err) != 0) {
            return -1;
        }
    }
    return 0;
}

static int check_relations(const struct sp_db *db, const struct sp_manifest *m,
                           const struct sp_installed *old, char *err)
{
    size_t i, k;

    for (i = 0; i < m->ndepends; i++) {
        const struct sp_relation *r = &m->depends[i];
        const struct sp_installed *dep = sp_db_find(db, r->name);

        if (strcmp(r->name, m->name) == 0)
            continue;
        if (dep == NULL) {
            sp_err(err, "%s depends on '%s', which is not installed", m->name, r->text);
            return -1;
        }
        if (!sp_relation_satisfied(r, dep->manifest.version)) {
            sp_err(err, "%s depends on '%s', but %s %s is installed", m->name, r->text,
                   dep->manifest.name, dep->manifest.version);
            return -1;
        }
    }
    for (i = 0; i < m->nconflicts; i++) {
        const struct sp_relation *r = &m->conflicts[i];
        const struct sp_installed *other = sp_db_find(db, r->name);

        if (other != NULL && other != old &&
            sp_relation_satisfied(r, other->manifest.version)) {
            sp_err(err, "%s conflicts with the installed %s %s ('%s')", m->name,
                   other->manifest.name, other->manifest.version, r->text);
            return -1;
        }
    }
    for (k = 0; k < db->npkgs; k++) {
        const struct sp_manifest *im = &db->pkgs[k].manifest;

        if (&db->pkgs[k] == old)
            continue;
        for (i = 0; i < im->nconflicts; i++) {
            if (strcmp(im->conflicts[i].name, m->name) == 0 &&
                sp_relation_satisfied(&im->conflicts[i], m->version)) {
                sp_err(err, "the installed %s conflicts with %s %s ('%s')", im->name,
                       m->name, m->version, im->conflicts[i].text);
                return -1;
            }
        }
        for (i = 0; i < im->ndepends; i++) {
            if (old != NULL && strcmp(im->depends[i].name, m->name) == 0 &&
                !sp_relation_satisfied(&im->depends[i], m->version)) {
                sp_err(err, "%s %s would break the installed %s ('depends = %s')", m->name,
                       m->version, im->name, im->depends[i].text);
                return -1;
            }
        }
    }
    return 0;
}

/* Plan every entry of the new manifest `m`; `old` is the installed version or NULL. */
static int plan_entries(struct plan *p, const struct sp_db *db, const struct sp_manifest *m,
                        const struct sp_installed *old, char *err)
{
    size_t i;

    for (i = 0; i < m->nentries; i++) {
        const struct sp_entry *e = &m->entries[i];
        const struct sp_installed *owner;
        struct stat st;
        int exists = sp_tree_lstat(db->rootfd, e->path, &st) == 0;

        if (!exists && errno != ENOENT) {
            sp_err(err, "%s: %s", e->path,
                   errno == ELOOP || errno == ENOTDIR
                       ? "a path component is a symlink or not a directory"
                       : strerror(errno));
            return -1;
        }
        if (e->type == SP_ENTRY_DIR) {
            if (exists && !S_ISDIR(st.st_mode)) {
                sp_err(err, "%s: exists and is not a directory", e->path);
                return -1;
            }
            if (!exists) {
                if (add(p, SP_J_MKDIR, e->path, err) != 0)
                    return -1;
                p->txn.lines[p->txn.n - 1].mode = e->mode;
                p->txn.lines[p->txn.n - 1].uid = e->uid;
                p->txn.lines[p->txn.n - 1].gid = e->gid;
                created_add(p, e->path);
            }
            continue;
        }
        owner = sp_db_owner(db, e->path, m->name, 0);
        if (owner != NULL) {
            sp_err(err, "%s: belongs to the installed package %s", e->path,
                   owner->manifest.name);
            return -1;
        }
        if (exists) {
            long at = old != NULL ? sp_manifest_find(&old->manifest, e->path,
                                                     strlen(e->path))
                                  : -1;
            const struct sp_entry *oe = at >= 0 ? &old->manifest.entries[at] : NULL;

            if (oe == NULL || oe->type == SP_ENTRY_DIR) {
                sp_err(err, "%s: exists and is not owned by any package", e->path);
                return -1;
            }
            if (S_ISDIR(st.st_mode)) {
                sp_err(err, "%s: is a directory", e->path);
                return -1;
            }
            if (e->type == SP_ENTRY_CONFIG && oe->type == SP_ENTRY_CONFIG &&
                config_modified(db, e->path, oe->sha256)) {
                if (!config_modified(db, e->path, e->sha256))
                    continue; /* already holds the new content */
                if (add(p, SP_J_PUTNEW, e->path, err) != 0 ||
                    sp_buf_appendf(&p->notices, "kept modified config file ") != 0 ||
                    sp_buf_appends(&p->notices, e->path) != 0 ||
                    sp_buf_appends(&p->notices, "; the new version is in ") != 0 ||
                    sp_buf_appends(&p->notices, e->path) != 0 ||
                    sp_buf_appends(&p->notices, ".slpkgnew\n") != 0) {
                    sp_err(err, "out of memory");
                    return -1;
                }
                continue;
            }
        }
        if (add(p, SP_J_PUT, e->path, err) != 0)
            return -1;
    }
    return 0;
}

static int make_dir(struct sp_db *db, const struct sp_jline *l, char *err)
{
    const char *base;
    int parent = sp_tree_parent(db->rootfd, l->arg, &base);
    int fd;

    if (parent < 0 || mkdirat(parent, base, 0700) != 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        if (parent >= 0)
            (void)close(parent);
        return -1;
    }
    fd = openat(parent, base, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 || fchmod(fd, l->mode) != 0 ||
        (geteuid() == 0 && fchown(fd, (uid_t)l->uid, (gid_t)l->gid) != 0) ||
        sp_fsync_dir(parent) != 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        if (fd >= 0)
            (void)close(fd);
        (void)close(parent);
        return -1;
    }
    (void)close(fd);
    (void)close(parent);
    return 0;
}

static int stage_file(struct sp_db *db, struct sp_package *pkg, const struct sp_jline *l,
                      char *err)
{
    const struct sp_manifest *m = &pkg->manifest;
    long at = sp_manifest_find(m, l->arg, strlen(l->arg));
    char staged[SP_COMPONENT_MAX + 16];
    const struct sp_entry *e;
    const char *base;
    int parent, fd;

    if (at < 0) {
        sp_err(err, "internal error: %s is not in the manifest", l->arg);
        return -1;
    }
    e = &m->entries[at];
    parent = sp_tree_parent(db->rootfd, l->arg, &base);
    if (parent < 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        return -1;
    }
    (void)snprintf(staged, sizeof staged, "%s.slpkg-new", base);
    if (unlinkat(parent, staged, 0) != 0 && errno != ENOENT) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        (void)close(parent);
        return -1;
    }
    fd = openat(parent, staged, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        (void)close(parent);
        return -1;
    }
    if (sp_package_copy(pkg, (size_t)at, fd, err) != 0) {
        (void)close(fd);
        (void)close(parent);
        return -1;
    }
    if (fchmod(fd, e->mode) != 0 ||
        (geteuid() == 0 && fchown(fd, (uid_t)e->uid, (gid_t)e->gid) != 0) ||
        fsync(fd) != 0 || close(fd) != 0 || sp_fsync_dir(parent) != 0) {
        sp_err(err, "%s: %s", l->arg, strerror(errno));
        (void)close(parent);
        return -1;
    }
    (void)close(parent);
    return 0;
}

/* Run a planned transaction. `pkg` (or NULL for a removal) supplies the new files. */
static int run(struct sp_db *db, struct plan *p, struct sp_package *pkg, char *err)
{
    char why[SP_ERR_SIZE];
    size_t i;

    if (sp_txn_begin(db, &p->txn, err) != 0)
        return -1;
    for (i = 0; i < p->txn.n; i++) {
        const struct sp_jline *l = &p->txn.lines[i];

        if (l->op == SP_J_MKDIR) {
            if (make_dir(db, l, err) != 0)
                goto rollback;
            sp_fault_point();
        } else if ((l->op == SP_J_PUT || l->op == SP_J_PUTNEW) && pkg != NULL) {
            if (stage_file(db, pkg, l, err) != 0)
                goto rollback;
            sp_fault_point();
        }
    }
    if (pkg != NULL) {
        /* Check the hashes of the files that are not written too: the whole package. */
        if (sp_package_check_payload(pkg, err) != 0)
            goto rollback;
        if (sp_db_stage(db, db->installedfd, pkg->manifest.name, pkg->manifest.raw,
                        pkg->manifest.text_len, err) != 0)
            goto rollback;
    }
    if (sp_db_stage_created(db, (char **)p->created, p->ncreated, err) != 0 ||
        sp_txn_commit(db, err) != 0)
        goto rollback;
    if (sp_txn_finish(db, &p->txn, err) != 0)
        return -1; /* committed: the next run completes it */
    if (p->notices.len > 0)
        fputs(p->notices.data, stderr);
    return 0;
rollback:
    if (sp_txn_rollback(db, &p->txn, why) != 0) {
        size_t used = strlen(err);

        (void)snprintf(err + used, SP_ERR_SIZE - used, "; rollback failed: %s", why);
    }
    return -1;
}

int sp_install(struct sp_db *db, const char *path, const struct sp_keyring *ring,
               int upgrade, char *err)
{
    struct sp_package pkg;
    const struct sp_installed *old;
    const struct sp_manifest *m;
    struct plan p;
    char old_version[SP_VERSION_MAX + 1] = "";
    int rc = -1;

    if (sp_package_open(path, ring, &pkg, err) != 0)
        return -1;
    m = &pkg.manifest;
    if (strcmp(m->arch, "x86_64") != 0 && strcmp(m->arch, "noarch") != 0) {
        sp_err(err, "%s: unsupported arch %s", path, m->arch);
        goto out_pkg;
    }
    old = sp_db_find(db, m->name);
    if (!upgrade && old != NULL) {
        sp_err(err, "%s %s is installed; use upgrade", m->name, old->manifest.version);
        goto out_pkg;
    }
    if (upgrade && old == NULL) {
        sp_err(err, "%s is not installed; use install", m->name);
        goto out_pkg;
    }
    if (upgrade && sp_version_compare(m->version, old->manifest.version) <= 0) {
        sp_err(err, "%s %s is not newer than the installed %s", m->name, m->version,
               old->manifest.version);
        goto out_pkg;
    }
    if (check_relations(db, m, old, err) != 0)
        goto out_pkg;
    if (plan_init(&p, db, upgrade ? "upgrade" : "install", m->name, m->nentries) != 0) {
        sp_err(err, "out of memory");
        goto out_pkg;
    }
    if (plan_entries(&p, db, m, old, err) != 0 ||
        (old != NULL && plan_drop(&p, db, &old->manifest, m, err) != 0) ||
        add(&p, SP_J_DBPUT, m->name, err) != 0)
        goto out_plan;
    if (old != NULL)
        (void)snprintf(old_version, sizeof old_version, "%s", old->manifest.version);
    if (run(db, &p, &pkg, err) != 0)
        goto out_plan;
    if (upgrade)
        printf("upgraded %s %s -> %s\n", m->name, old_version, m->version);
    else
        printf("installed %s %s\n", m->name, m->version);
    rc = 0;
out_plan:
    plan_free(&p);
out_pkg:
    sp_package_close(&pkg);
    return rc;
}

int sp_remove(struct sp_db *db, const char *name, char *err)
{
    const struct sp_installed *old = sp_db_find(db, name);
    struct plan p;
    size_t k, i;
    int rc = -1;

    if (old == NULL) {
        sp_err(err, "%s is not installed", name);
        return -1;
    }
    for (k = 0; k < db->npkgs; k++) {
        const struct sp_manifest *im = &db->pkgs[k].manifest;

        if (&db->pkgs[k] == old)
            continue;
        for (i = 0; i < im->ndepends; i++) {
            if (strcmp(im->depends[i].name, name) == 0) {
                sp_err(err, "the installed %s depends on %s ('%s')", im->name, name,
                       im->depends[i].text);
                return -1;
            }
        }
    }
    if (plan_init(&p, db, "remove", name, 0) != 0) {
        sp_err(err, "out of memory");
        return -1;
    }
    if (plan_drop(&p, db, &old->manifest, NULL, err) != 0 ||
        add(&p, SP_J_DBDELETE, name, err) != 0)
        goto out;
    {
        char version[SP_VERSION_MAX + 1];

        (void)snprintf(version, sizeof version, "%s", old->manifest.version);
        if (run(db, &p, NULL, err) != 0)
            goto out;
        printf("removed %s %s\n", name, version);
    }
    rc = 0;
out:
    plan_free(&p);
    return rc;
}
