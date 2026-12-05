/*
 * Installing and upgrading by name from repositories (docs/SLOPPKG.md §8 Resolution).
 * Greedy and without backtracking: every name gets the highest version that satisfies
 * the relations known when it is chosen, and the whole set is checked again at the end.
 * Everything that can refuse the request is checked before anything is fetched.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sloppkg.h"

struct node {
    const char *name;
    const struct sp_index_pkg *pick;   /* the version to install, or NULL to keep */
    const struct sp_installed *inst;   /* the installed version, if any */
    int requested;
    int mark;                          /* depth-first search: 0, 1 (on the stack), 2 */
};

struct res {
    struct sp_db *db;
    struct sp_repos *repos;
    struct node *nodes;
    size_t n, cap;
    size_t *order;                     /* picked nodes, dependencies first */
    size_t norder;
    char *err;
};

static struct node *find_node(struct res *r, const char *name)
{
    size_t i;

    for (i = 0; i < r->n; i++)
        if (strcmp(r->nodes[i].name, name) == 0)
            return &r->nodes[i];
    return NULL;
}

static struct node *add_node(struct res *r, const char *name, int requested)
{
    struct node *n;

    if (r->n == r->cap) {
        size_t cap = r->cap == 0 ? 16 : r->cap * 2;
        struct node *grown = realloc(r->nodes, cap * sizeof *grown);

        if (grown == NULL) {
            sp_err(r->err, "out of memory");
            return NULL;
        }
        r->nodes = grown;
        r->cap = cap;
    }
    n = &r->nodes[r->n++];
    memset(n, 0, sizeof *n);
    n->name = name;
    n->inst = sp_db_find(r->db, name);
    n->requested = requested;
    return n;
}

/*
 * Call `fn` for every relation that currently names `name`: the depends of every chosen
 * version, and of every installed package that is not being replaced.
 */
typedef int (*relation_fn)(void *ctx, const struct sp_relation *rel, const char *from);

static int each_relation(struct res *r, const char *name, relation_fn fn, void *ctx)
{
    size_t i, k;

    for (i = 0; i < r->n; i++) {
        const struct sp_index_pkg *p = r->nodes[i].pick;

        if (p == NULL)
            continue;
        for (k = 0; k < p->ndepends; k++)
            if (strcmp(p->depends[k].name, name) == 0 && fn(ctx, &p->depends[k], p->name) != 0)
                return -1;
    }
    for (i = 0; i < r->db->npkgs; i++) {
        const struct sp_manifest *m = &r->db->pkgs[i].manifest;
        const struct node *replaced = find_node(r, m->name);

        if (replaced != NULL && replaced->pick != NULL)
            continue;
        for (k = 0; k < m->ndepends; k++)
            if (strcmp(m->depends[k].name, name) == 0 && fn(ctx, &m->depends[k], m->name) != 0)
                return -1;
    }
    return 0;
}

struct check_ctx {
    const char *version;
    const struct sp_relation *failed;
    const char *from;
};

static int check_one(void *ctx, const struct sp_relation *rel, const char *from)
{
    struct check_ctx *c = ctx;

    if (!sp_relation_satisfied(rel, c->version)) {
        c->failed = rel;
        c->from = from;
        return -1;
    }
    return 0;
}

struct list_ctx {
    struct sp_buf *buf;
};

static int list_one(void *ctx, const struct sp_relation *rel, const char *from)
{
    struct list_ctx *c = ctx;

    return sp_buf_appendf(c->buf, "%s '%s' (from %s)", c->buf->len > 0 ? "," : "", rel->text,
                          from) != 0
               ? -1
               : 0;
}

/* The highest version of `name` satisfying every current relation, newer than `above`. */
static const struct sp_index_pkg *best(struct res *r, const char *name, const char *above,
                                       int *exists)
{
    const struct sp_index_pkg *found = NULL;
    size_t i, k;

    *exists = 0;
    for (i = 0; i < r->repos->count; i++) {
        const struct sp_index *idx = &r->repos->repos[i].index;

        for (k = 0; k < idx->npkgs; k++) {
            const struct sp_index_pkg *p = &idx->pkgs[k];
            struct check_ctx c = {p->version, NULL, NULL};

            if (strcmp(p->name, name) != 0)
                continue;
            *exists = 1;
            if (above != NULL && sp_version_compare(p->version, above) <= 0)
                continue;
            if (found != NULL && sp_version_compare(p->version, found->version) <= 0)
                continue;
            if (each_relation(r, name, check_one, &c) != 0)
                continue;
            found = p;
        }
    }
    return found;
}

static int refuse_no_version(struct res *r, const struct node *n, int exists)
{
    struct sp_buf why = {0};
    struct list_ctx c = {&why};

    if (!exists) {
        sp_err(r->err, "no package %s in the repositories", n->name);
        return -1;
    }
    if (n->requested && n->inst != NULL) {
        (void)sp_buf_append(&why, "", 0);
        (void)each_relation(r, n->name, list_one, &c);
        sp_err(r->err, "no newer version of %s than %s satisfies its relations%s%s", n->name,
               n->inst->manifest.version, why.len ? ":" : "", why.data);
    } else {
        (void)sp_buf_append(&why, "", 0);
        (void)each_relation(r, n->name, list_one, &c);
        sp_err(r->err, "no version of %s satisfies%s", n->name,
               why.len ? why.data : " the request");
    }
    sp_buf_free(&why);
    return -1;
}

static int choose(struct res *r)
{
    size_t i, k;

    for (i = 0; i < r->n; i++) {
        struct node *n = &r->nodes[i];
        int exists;

        if (n->inst != NULL && !n->requested)
            continue; /* an installed dependency is kept; checked at the end */
        n->pick = best(r, n->name, n->requested && n->inst != NULL ? n->inst->manifest.version
                                                                   : NULL,
                       &exists);
        if (n->pick == NULL)
            return refuse_no_version(r, n, exists);
        for (k = 0; k < n->pick->ndepends; k++) {
            const char *dep = n->pick->depends[k].name;

            if (find_node(r, dep) == NULL && add_node(r, dep, 0) == NULL)
                return -1;
            n = &r->nodes[i]; /* add_node may move the array */
        }
    }
    return 0;
}

/* After every choice: each chosen and each kept version must satisfy every relation. */
static int validate(struct res *r)
{
    size_t i;

    for (i = 0; i < r->n; i++) {
        const struct node *n = &r->nodes[i];
        const char *version = n->pick != NULL ? n->pick->version
                              : n->inst != NULL ? n->inst->manifest.version
                                                : NULL;
        struct check_ctx c;

        if (version == NULL)
            continue;
        c.version = version;
        c.failed = NULL;
        c.from = NULL;
        if (each_relation(r, n->name, check_one, &c) != 0) {
            if (n->pick != NULL)
                sp_err(r->err, "%s %s was chosen, but '%s' (from %s) excludes it", n->name,
                       version, c.failed->text, c.from);
            else
                sp_err(r->err, "the installed %s %s does not satisfy '%s' (from %s); "
                       "upgrade it first", n->name, version, c.failed->text, c.from);
            return -1;
        }
    }
    return 0;
}

static int conflicts(struct res *r)
{
    size_t i, k, j;

    for (i = 0; i < r->n; i++) {
        const struct sp_index_pkg *p = r->nodes[i].pick;

        if (p == NULL)
            continue;
        /* The new package's conflicts against the final set. */
        for (k = 0; k < p->nconflicts; k++) {
            const struct sp_relation *rel = &p->conflicts[k];
            const struct node *other = find_node(r, rel->name);
            const char *version = NULL;

            if (strcmp(rel->name, p->name) == 0)
                continue;
            if (other != NULL && other->pick != NULL)
                version = other->pick->version;
            else if (sp_db_find(r->db, rel->name) != NULL)
                version = sp_db_find(r->db, rel->name)->manifest.version;
            if (version != NULL && sp_relation_satisfied(rel, version)) {
                sp_err(r->err, "%s %s conflicts with %s %s ('%s')", p->name, p->version,
                       rel->name, version, rel->text);
                return -1;
            }
        }
        /* Conflicts of the other new packages and of kept installed ones against it. */
        for (j = 0; j < r->n; j++) {
            const struct sp_index_pkg *q = r->nodes[j].pick;

            if (q == NULL || q == p)
                continue;
            for (k = 0; k < q->nconflicts; k++)
                if (strcmp(q->conflicts[k].name, p->name) == 0 &&
                    sp_relation_satisfied(&q->conflicts[k], p->version)) {
                    sp_err(r->err, "%s %s conflicts with %s %s ('%s')", q->name, q->version,
                           p->name, p->version, q->conflicts[k].text);
                    return -1;
                }
        }
        for (j = 0; j < r->db->npkgs; j++) {
            const struct sp_manifest *m = &r->db->pkgs[j].manifest;
            const struct node *replaced = find_node(r, m->name);

            if (replaced != NULL && replaced->pick != NULL)
                continue;
            for (k = 0; k < m->nconflicts; k++)
                if (strcmp(m->conflicts[k].name, p->name) == 0 &&
                    sp_relation_satisfied(&m->conflicts[k], p->version)) {
                    sp_err(r->err, "the installed %s conflicts with %s %s ('%s')", m->name,
                           p->name, p->version, m->conflicts[k].text);
                    return -1;
                }
        }
    }
    return 0;
}

static int visit(struct res *r, size_t i, struct sp_buf *path)
{
    struct node *n = &r->nodes[i];
    size_t k;

    if (n->mark == 2 || n->pick == NULL)
        return 0;
    if (n->mark == 1) {
        (void)sp_buf_appends(path, n->name);
        sp_err(r->err, "dependency cycle: %s", path->data);
        return -1;
    }
    n->mark = 1;
    {
        size_t keep = path->len;

        (void)sp_buf_appends(path, n->name);
        (void)sp_buf_appends(path, " -> ");
        for (k = 0; k < n->pick->ndepends; k++) {
            const struct node *dep = find_node(r, n->pick->depends[k].name);

            if (dep != NULL && strcmp(dep->name, n->name) != 0 &&
                visit(r, (size_t)(dep - r->nodes), path) != 0)
                return -1;
        }
        path->len = keep;
        path->data[keep] = '\0';
    }
    r->nodes[i].mark = 2;
    r->order[r->norder++] = i;
    return 0;
}

static int topo(struct res *r)
{
    struct sp_buf path = {0};
    size_t i;
    int rc = 0;

    r->order = calloc(r->n + 1, sizeof *r->order);
    if (r->order == NULL || sp_buf_append(&path, "", 0) != 0) {
        sp_err(r->err, "out of memory");
        return -1;
    }
    for (i = 0; i < r->n && rc == 0; i++)
        rc = visit(r, i, &path);
    sp_buf_free(&path);
    return rc;
}

/* The verified package must say exactly what the index said about it. */
static int matches_index(const struct sp_manifest *m, const struct sp_index_pkg *p)
{
    size_t i;

    if (strcmp(m->name, p->name) != 0 || strcmp(m->version, p->version) != 0 ||
        m->ndepends != p->ndepends || m->nconflicts != p->nconflicts)
        return 0;
    for (i = 0; i < m->ndepends; i++)
        if (strcmp(m->depends[i].text, p->depends[i].text) != 0)
            return 0;
    for (i = 0; i < m->nconflicts; i++)
        if (strcmp(m->conflicts[i].text, p->conflicts[i].text) != 0)
            return 0;
    return 1;
}

static int fetch_checked(struct res *r, int cachefd, const struct sp_index_pkg *p)
{
    const struct sp_repo *repo = &r->repos->repos[p->repo];
    unsigned char digest[32];
    unsigned long size;
    char why[SP_ERR_SIZE];
    int fd;

    (void)unlinkat(cachefd, p->filename, 0);
    fd = openat(cachefd, p->filename, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        sp_err(r->err, "cache/%s: %s", p->filename, strerror(errno));
        return -1;
    }
    if (sp_fetch(repo->url, p->filename, fd, p->size, why) < 0) {
        sp_err(r->err, "%s %s from %s: %s", p->name, p->version, repo->name, why);
        goto fail;
    }
    {
        slop_sha256_ctx ctx;

        size = 0;
        slop_sha256_init(&ctx);
        if (lseek(fd, 0, SEEK_SET) != 0)
            goto io;
        for (;;) {
            unsigned char chunk[65536];
            ssize_t n = read(fd, chunk, sizeof chunk);

            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0)
                goto io;
            if (n == 0)
                break;
            slop_sha256_update(&ctx, chunk, (size_t)n);
            size += (unsigned long)n;
        }
        slop_sha256_final(&ctx, digest);
    }
    if (size != p->size || memcmp(digest, p->sha256, 32) != 0) {
        sp_err(r->err, "%s %s from %s: the file's size or SHA-256 differs from the index",
               p->name, p->version, repo->name);
        goto fail;
    }
    if (fsync(fd) != 0)
        goto io;
    (void)close(fd);
    return 0;
io:
    sp_err(r->err, "cache/%s: %s", p->filename, strerror(errno));
fail:
    (void)close(fd);
    (void)unlinkat(cachefd, p->filename, 0);
    return -1;
}

int sp_install_names(struct sp_db *db, struct sp_repos *repos, const struct sp_keyring *ring,
                     char **names, size_t count, int upgrade, char *err)
{
    struct res r;
    size_t i;
    int cachefd = -1, rc = -1;

    memset(&r, 0, sizeof r);
    r.db = db;
    r.repos = repos;
    r.err = err;
    if (upgrade && count == 0) {
        /* Every installed package that has a newer version anywhere. */
        for (i = 0; i < db->npkgs; i++) {
            const struct sp_manifest *m = &db->pkgs[i].manifest;
            size_t a, k;
            int newer = 0;

            for (a = 0; a < repos->count && !newer; a++)
                for (k = 0; k < repos->repos[a].index.npkgs; k++)
                    if (strcmp(repos->repos[a].index.pkgs[k].name, m->name) == 0 &&
                        sp_version_compare(repos->repos[a].index.pkgs[k].version,
                                           m->version) > 0)
                        newer = 1;
            if (newer && add_node(&r, m->name, 1) == NULL)
                goto out;
        }
        if (r.n == 0) {
            printf("everything is up to date\n");
            rc = 0;
            goto out;
        }
    }
    for (i = 0; i < count; i++) {
        const struct sp_installed *inst = sp_db_find(db, names[i]);

        if (!sp_name_valid(names[i], strlen(names[i]))) {
            sp_err(err, "%s: not a package name", names[i]);
            goto out;
        }
        if (!upgrade && inst != NULL) {
            sp_err(err, "%s %s is installed; use upgrade", names[i], inst->manifest.version);
            goto out;
        }
        if (upgrade && inst == NULL) {
            sp_err(err, "%s is not installed; use install", names[i]);
            goto out;
        }
        if (find_node(&r, names[i]) == NULL && add_node(&r, names[i], 1) == NULL)
            goto out;
    }
    if (choose(&r) != 0 || validate(&r) != 0 || conflicts(&r) != 0 || topo(&r) != 0)
        goto out;

    cachefd = sp_tree_open_dir(db->dbfd, "cache", 1, err);
    if (cachefd < 0)
        goto out;
    for (i = 0; i < r.norder; i++)
        if (fetch_checked(&r, cachefd, r.nodes[r.order[i]].pick) != 0)
            goto out_cache;
    for (i = 0; i < r.norder; i++) {
        const struct node *n = &r.nodes[r.order[i]];
        char path[SP_PATH_MAX + 64];
        struct sp_package pkg;
        int ok;

        if (snprintf(path, sizeof path, "%s/var/lib/slop/pkg/cache/%s",
                     strcmp(db->root, "/") == 0 ? "" : db->root, n->pick->filename) >=
            (int)sizeof path) {
            sp_err(err, "--root path too long");
            goto out_cache;
        }
        if (sp_package_open(path, ring, &pkg, err) != 0)
            goto out_cache;
        ok = matches_index(&pkg.manifest, n->pick);
        sp_package_close(&pkg);
        if (!ok) {
            sp_err(err, "%s %s: the package does not match its index entry", n->pick->name,
                   n->pick->version);
            goto out_cache;
        }
        if (sp_install(db, path, ring, n->inst != NULL, err) != 0 || sp_db_reload(db, err) != 0)
            goto out_cache;
        (void)unlinkat(cachefd, n->pick->filename, 0);
    }
    rc = 0;
out_cache:
    for (i = 0; i < r.norder; i++)
        (void)unlinkat(cachefd, r.nodes[r.order[i]].pick->filename, 0);
    (void)close(cachefd);
out:
    free(r.nodes);
    free(r.order);
    return rc;
}
