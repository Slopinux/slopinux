/*
 * `sloppkg build`: make a signed .slpkg from a spec file and a staging tree
 * (docs/SLOPPKG.md §6). The output is canonical: entries sorted bytewise, relations
 * sorted, uid and gid 0, modes from the staging tree. Ed25519 signing is
 * deterministic, so the same input always gives the same bytes.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

struct item {
    enum sp_entry_type type;
    unsigned int mode;
    unsigned long size;
    unsigned char sha256[SLOP_SHA256_DIGEST_SIZE];
    char *path;
};

struct walk {
    struct item *items;
    size_t count;
    size_t cap;
    unsigned long payload;
    char *err;
};

struct spec {
    struct sp_buf text;
    const char *name, *version, *arch, *summary;
    const char *depends[SP_RELATIONS_MAX];
    size_t ndepends;
    const char *conflicts[SP_RELATIONS_MAX];
    size_t nconflicts;
    const char **config;
    size_t nconfig;
};

static int add_item(struct walk *w, const struct item *it)
{
    if (w->count == SP_ENTRIES_MAX) {
        sp_err(w->err, "more than %lu entries in the staging tree", SP_ENTRIES_MAX);
        return -1;
    }
    if (w->count == w->cap) {
        size_t cap = w->cap == 0 ? 64 : w->cap * 2;
        struct item *grown = realloc(w->items, cap * sizeof *grown);

        if (grown == NULL) {
            sp_err(w->err, "out of memory");
            return -1;
        }
        w->items = grown;
        w->cap = cap;
    }
    w->items[w->count++] = *it;
    return 0;
}

static int hash_fd(int fd, unsigned long size, unsigned char out[32], const char *path,
                   char *err)
{
    slop_sha256_ctx ctx;
    unsigned long left = size;

    slop_sha256_init(&ctx);
    while (left > 0) {
        unsigned char chunk[65536];
        size_t take = left < sizeof chunk ? (size_t)left : sizeof chunk;

        if (sp_read_full(fd, chunk, take) != 0) {
            sp_err(err, "%s: %s", path, strerror(errno));
            return -1;
        }
        slop_sha256_update(&ctx, chunk, take);
        left -= take;
    }
    slop_sha256_final(&ctx, out);
    return 0;
}

/* Walk the directory `dirfd` whose package path is `prefix` ("" for the root). */
static int walk_dir(struct walk *w, int dirfd, const char *prefix)
{
    struct dirent *entry;
    DIR *listing = fdopendir(dirfd);

    if (listing == NULL) {
        sp_err(w->err, "%s: %s", prefix[0] ? prefix : ".", strerror(errno));
        (void)close(dirfd);
        return -1;
    }
    errno = 0;
    while ((entry = readdir(listing)) != NULL) {
        const char *name = entry->d_name;
        struct sp_buf path = {0};
        struct item it;
        struct stat st;
        const char *why;
        int fd;

        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;
        if ((prefix[0] && (sp_buf_appends(&path, prefix) != 0 ||
                           sp_buf_appends(&path, "/") != 0)) ||
            sp_buf_appends(&path, name) != 0) {
            sp_err(w->err, "out of memory");
            goto fail;
        }
        why = sp_path_problem(path.data, path.len);
        if (why != NULL) {
            sp_err(w->err, "%s: %s", path.data, why);
            goto fail;
        }
        fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            sp_err(w->err, "%s: %s", path.data,
                   errno == ELOOP ? "symlinks cannot be packaged" : strerror(errno));
            goto fail;
        }
        if (fstat(fd, &st) != 0) {
            sp_err(w->err, "%s: %s", path.data, strerror(errno));
            (void)close(fd);
            goto fail;
        }
        if ((st.st_mode & 07000) != 0) {
            sp_err(w->err, "%s: setuid, setgid and sticky bits cannot be packaged",
                   path.data);
            (void)close(fd);
            goto fail;
        }
        memset(&it, 0, sizeof it);
        it.mode = (unsigned int)(st.st_mode & 0777);
        it.path = path.data;
        if (S_ISDIR(st.st_mode)) {
            it.type = SP_ENTRY_DIR;
            if (add_item(w, &it) != 0) {
                (void)close(fd);
                goto fail;
            }
            if (walk_dir(w, fd, it.path) != 0)
                goto fail_owned;
        } else if (S_ISREG(st.st_mode)) {
            it.type = SP_ENTRY_FILE;
            it.size = (unsigned long)st.st_size;
            if (it.size > SP_FILE_SIZE_MAX || it.size > SP_PAYLOAD_MAX - w->payload) {
                sp_err(w->err, "%s: file too large for a package", path.data);
                (void)close(fd);
                goto fail;
            }
            w->payload += it.size;
            if (hash_fd(fd, it.size, it.sha256, path.data, w->err) != 0) {
                (void)close(fd);
                goto fail;
            }
            (void)close(fd);
            if (add_item(w, &it) != 0)
                goto fail;
        } else {
            sp_err(w->err, "%s: only directories and regular files can be packaged",
                   path.data);
            (void)close(fd);
            goto fail;
        }
        errno = 0;
        continue;
fail:
        sp_buf_free(&path);
fail_owned:
        (void)closedir(listing);
        return -1;
    }
    if (errno != 0) {
        sp_err(w->err, "%s: %s", prefix[0] ? prefix : ".", strerror(errno));
        (void)closedir(listing);
        return -1;
    }
    (void)closedir(listing);
    return 0;
}

/* Bytewise merge sort of the items by path. */
static void sort_items(struct item *items, struct item *tmp, size_t n)
{
    size_t mid, i, j, k;

    if (n < 2)
        return;
    mid = n / 2;
    sort_items(items, tmp, mid);
    sort_items(items + mid, tmp, n - mid);
    i = 0;
    j = mid;
    k = 0;
    while (i < mid && j < n)
        tmp[k++] = strcmp(items[i].path, items[j].path) <= 0 ? items[i++] : items[j++];
    while (i < mid)
        tmp[k++] = items[i++];
    while (j < n)
        tmp[k++] = items[j++];
    memcpy(items, tmp, n * sizeof *items);
}

static void sort_strings(const char **v, size_t n)
{
    size_t i, j;

    for (i = 1; i < n; i++) {
        const char *x = v[i];

        for (j = i; j > 0 && strcmp(v[j - 1], x) > 0; j--)
            v[j] = v[j - 1];
        v[j] = x;
    }
}

static int parse_spec(const char *path, struct spec *s, char *err)
{
    char *p, *line;
    size_t lineno = 0;

    memset(s, 0, sizeof *s);
    if (sp_read_file(path, 65536, &s->text, err) != 0)
        return -1;
    s->config = calloc(SP_ENTRIES_MAX, sizeof *s->config);
    if (s->config == NULL) {
        sp_err(err, "out of memory");
        return -1;
    }
    if (strlen(s->text.data) != s->text.len) {
        sp_err(err, "%s: NUL byte in the spec", path);
        return -1;
    }
    p = s->text.data;
    while (*p != '\0') {
        char *nl = strchr(p, '\n');
        const char *value;
        const char *eq;
        size_t klen;

        lineno++;
        if (nl == NULL) {
            sp_err(err, "%s:%lu: no final newline", path, (unsigned long)lineno);
            return -1;
        }
        *nl = '\0';
        line = p;
        p = nl + 1;
        if (line[0] == '\0' || line[0] == '#')
            continue;
        eq = strstr(line, " = ");
        if (eq == NULL) {
            sp_err(err, "%s:%lu: expected 'key = value'", path, (unsigned long)lineno);
            return -1;
        }
        klen = (size_t)(eq - line);
        value = eq + 3;
#define KEY(k) (klen == sizeof(k) - 1 && memcmp(line, k, klen) == 0)
#define ONCE(field)                                                                    \
    do {                                                                               \
        if (s->field != NULL) {                                                        \
            sp_err(err, "%s:%lu: repeated key", path, (unsigned long)lineno);         \
            return -1;                                                                 \
        }                                                                              \
        s->field = value;                                                              \
    } while (0)
        if (KEY("name"))
            ONCE(name);
        else if (KEY("version"))
            ONCE(version);
        else if (KEY("arch"))
            ONCE(arch);
        else if (KEY("summary"))
            ONCE(summary);
        else if (KEY("depends") || KEY("conflicts")) {
            struct sp_relation rel;
            int dep = KEY("depends");
            size_t *count = dep ? &s->ndepends : &s->nconflicts;

            if (sp_relation_parse(value, &rel) != 0) {
                sp_err(err, "%s:%lu: bad relation", path, (unsigned long)lineno);
                return -1;
            }
            if (*count == SP_RELATIONS_MAX) {
                sp_err(err, "%s:%lu: too many relations", path, (unsigned long)lineno);
                return -1;
            }
            (dep ? s->depends : s->conflicts)[(*count)++] = value;
        } else if (KEY("config")) {
            const char *why = sp_path_problem(value, strlen(value));

            if (why != NULL) {
                sp_err(err, "%s:%lu: %s", path, (unsigned long)lineno, why);
                return -1;
            }
            if (s->nconfig == SP_ENTRIES_MAX) {
                sp_err(err, "%s:%lu: too many config lines", path, (unsigned long)lineno);
                return -1;
            }
            s->config[s->nconfig++] = value;
        } else {
            sp_err(err, "%s:%lu: unknown key", path, (unsigned long)lineno);
            return -1;
        }
#undef KEY
#undef ONCE
    }
    if (s->name == NULL || s->version == NULL || s->arch == NULL || s->summary == NULL) {
        sp_err(err, "%s: name, version, arch and summary are required", path);
        return -1;
    }
    sort_strings(s->depends, s->ndepends);
    sort_strings(s->conflicts, s->nconflicts);
    return 0;
}

static void free_spec(struct spec *s)
{
    sp_buf_free(&s->text);
    free(s->config);
}

static int write_package(const char *out_path, const unsigned char seed[32],
                         const struct sp_buf *manifest, int staging,
                         const struct walk *w, char *err)
{
    unsigned char header[SP_HEADER_SIZE];
    unsigned char *signed_bytes;
    size_t len = manifest->len;
    size_t i;
    int fd;

    memcpy(header, SP_MAGIC, SP_MAGIC_SIZE);
    header[8] = (unsigned char)len;
    header[9] = (unsigned char)(len >> 8);
    header[10] = (unsigned char)(len >> 16);
    header[11] = (unsigned char)(len >> 24);
    slop_ed25519_public_key(seed, header + 12);
    signed_bytes = malloc(SP_SIGNED_PREFIX + len);
    if (signed_bytes == NULL) {
        sp_err(err, "out of memory");
        return -1;
    }
    memcpy(signed_bytes, header, SP_SIGNED_PREFIX);
    memcpy(signed_bytes + SP_SIGNED_PREFIX, manifest->data, len);
    slop_ed25519_sign(seed, signed_bytes, SP_SIGNED_PREFIX + len, header + 44);
    free(signed_bytes);

    fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
              0644);
    if (fd < 0) {
        sp_err(err, "%s: %s", out_path, strerror(errno));
        return -1;
    }
    if (sp_write_full(fd, header, sizeof header) != 0 ||
        sp_write_full(fd, manifest->data, len) != 0) {
        sp_err(err, "%s: %s", out_path, strerror(errno));
        goto fail;
    }
    for (i = 0; i < w->count; i++) {
        const struct item *it = &w->items[i];
        unsigned char check[32];
        slop_sha256_ctx ctx;
        unsigned long left = it->size;
        struct stat st;
        int in;

        if (it->type == SP_ENTRY_DIR)
            continue;
        in = openat(staging, it->path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (in < 0 || fstat(in, &st) != 0 || !S_ISREG(st.st_mode) ||
            (unsigned long)st.st_size != it->size) {
            sp_err(err, "%s: changed while the package was built", it->path);
            if (in >= 0)
                (void)close(in);
            goto fail;
        }
        slop_sha256_init(&ctx);
        while (left > 0) {
            unsigned char chunk[65536];
            size_t take = left < sizeof chunk ? (size_t)left : sizeof chunk;

            if (sp_read_full(in, chunk, take) != 0 || sp_write_full(fd, chunk, take) != 0) {
                sp_err(err, "%s: %s", it->path, strerror(errno));
                (void)close(in);
                goto fail;
            }
            slop_sha256_update(&ctx, chunk, take);
            left -= take;
        }
        (void)close(in);
        slop_sha256_final(&ctx, check);
        if (memcmp(check, it->sha256, 32) != 0) {
            sp_err(err, "%s: changed while the package was built", it->path);
            goto fail;
        }
    }
    if (fsync(fd) != 0 || close(fd) != 0) {
        sp_err(err, "%s: %s", out_path, strerror(errno));
        (void)unlink(out_path);
        return -1;
    }
    return 0;
fail:
    (void)close(fd);
    (void)unlink(out_path);
    return -1;
}

int sp_build(const char *secret_path, const char *out_path, const char *spec_path,
             const char *staging_path, char *err)
{
    struct spec s;
    struct walk w = {0};
    struct sp_buf manifest = {0};
    struct sp_manifest check;
    unsigned char seed[32];
    struct item *tmp = NULL;
    int staging = -1, have_seed = 0, rc = -1;
    size_t i, k;

    w.err = err;
    if (parse_spec(spec_path, &s, err) != 0)
        goto out;
    if (sp_key_read(secret_path, seed, 1, err) != 0)
        goto out;
    have_seed = 1;
    staging = open(staging_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (staging < 0) {
        sp_err(err, "%s: %s", staging_path, strerror(errno));
        goto out;
    }
    {
        int walkfd = openat(staging, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

        if (walkfd < 0) {
            sp_err(err, "%s: %s", staging_path, strerror(errno));
            goto out;
        }
        if (walk_dir(&w, walkfd, "") != 0)
            goto out;
    }
    tmp = malloc((w.count ? w.count : 1) * sizeof *tmp);
    if (tmp == NULL) {
        sp_err(err, "out of memory");
        goto out;
    }
    sort_items(w.items, tmp, w.count);

    for (k = 0; k < s.nconfig; k++) {
        int found = 0;

        for (i = 0; i < w.count; i++) {
            if (strcmp(w.items[i].path, s.config[k]) == 0) {
                if (w.items[i].type == SP_ENTRY_DIR) {
                    sp_err(err, "%s: a config entry must be a regular file", s.config[k]);
                    goto out;
                }
                w.items[i].type = SP_ENTRY_CONFIG;
                found = 1;
            }
        }
        if (!found) {
            sp_err(err, "%s: config file not in the staging tree", s.config[k]);
            goto out;
        }
    }

    if (sp_buf_appendf(&manifest, "format = 1\nname = %s\nversion = %s\narch = %s\n",
                       s.name, s.version, s.arch) != 0 ||
        sp_buf_appends(&manifest, "summary = ") != 0 ||
        sp_buf_appends(&manifest, s.summary) != 0 || sp_buf_appends(&manifest, "\n") != 0) {
        sp_err(err, "out of memory");
        goto out;
    }
    for (i = 0; i < s.ndepends + s.nconflicts; i++) {
        int dep = i < s.ndepends;

        if (sp_buf_appendf(&manifest, "%s = %s\n", dep ? "depends" : "conflicts",
                           dep ? s.depends[i] : s.conflicts[i - s.ndepends]) != 0) {
            sp_err(err, "out of memory");
            goto out;
        }
    }
    for (i = 0; i < w.count; i++) {
        const struct item *it = &w.items[i];
        char hex[65];
        int ok;

        if (it->type == SP_ENTRY_DIR) {
            ok = sp_buf_appendf(&manifest, "dir 0%03o 0 0 ", it->mode) == 0;
        } else {
            sp_hex(hex, it->sha256, 32);
            ok = sp_buf_appendf(&manifest, "%s 0%03o 0 0 %lu %s ",
                                it->type == SP_ENTRY_CONFIG ? "config" : "file", it->mode,
                                it->size, hex) == 0;
        }
        if (!ok || sp_buf_appends(&manifest, it->path) != 0 ||
            sp_buf_appends(&manifest, "\n") != 0) {
            sp_err(err, "out of memory");
            goto out;
        }
    }
    /* The builder's own output must pass the reader's checks. */
    {
        char why[SP_ERR_SIZE];

        if (sp_manifest_parse(manifest.data, manifest.len, &check, why) != 0) {
            sp_err(err, "%s: %s", spec_path, why);
            goto out;
        }
        sp_manifest_free(&check);
    }
    rc = write_package(out_path, seed, &manifest, staging, &w, err);
out:
    if (have_seed)
        slop_wipe(seed, sizeof seed);
    if (staging >= 0)
        (void)close(staging);
    for (i = 0; i < w.count; i++)
        free(w.items[i].path);
    free(w.items);
    free(tmp);
    sp_buf_free(&manifest);
    free_spec(&s);
    return rc;
}
