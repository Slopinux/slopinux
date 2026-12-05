/*
 * Repository indexes, repos.conf and `update` (docs/SLOPPKG.md §8). An index is signed
 * like a package and its text is canonical; it is checked again every time a stored
 * copy is loaded.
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

#define SERIAL_MAX 9223372036854775807UL

static unsigned long load_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

static int filename_valid(const char *name, size_t len)
{
    size_t i;

    if (len < 7 || len > SP_COMPONENT_MAX || strcmp(name + len - 6, ".slpkg") != 0)
        return 0;
    for (i = 0; i < len; i++) {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '+' || c == '-'))
            return 0;
    }
    return 1;
}

void sp_index_free(struct sp_index *idx)
{
    free(idx->text);
    free(idx->pkgs);
    free(idx->relations);
    memset(idx, 0, sizeof *idx);
}

static const char *value_of(const char *line, const char *key)
{
    size_t klen = strlen(key);

    if (strncmp(line, key, klen) != 0 || strncmp(line + klen, " = ", 3) != 0)
        return NULL;
    return line + klen + 3;
}

int sp_index_parse(const char *data, size_t len, struct sp_index *idx, char *err)
{
    char **lines = NULL;
    size_t nlines = 0, i, nrel = 0, npkg = 0, at;
    const char *v;
    int rc = -1;

    memset(idx, 0, sizeof *idx);
    if (len == 0 || len > SP_INDEX_MAX || data[len - 1] != '\n') {
        sp_err(err, "index: empty, too large or without a final newline");
        return -1;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];

        if (c == '\n') {
            if (i == 0 || data[i - 1] == '\n') {
                sp_err(err, "index line %lu: empty line", (unsigned long)(nlines + 1));
                return -1;
            }
            nlines++;
        } else if (c < 0x20 || c > 0x7e) {
            sp_err(err, "index line %lu: byte 0x%02x is not printable ASCII",
                   (unsigned long)(nlines + 1), c);
            return -1;
        }
    }
    idx->text = malloc(len + 1);
    lines = calloc(nlines, sizeof *lines);
    if (idx->text == NULL || lines == NULL) {
        sp_err(err, "out of memory");
        goto out;
    }
    memcpy(idx->text, data, len);
    idx->text[len] = '\0';
    {
        char *p = idx->text;

        for (i = 0; i < nlines; i++) {
            char *nl = strchr(p, '\n');

            if (nl == NULL) {
                sp_err(err, "index: internal line count error");
                goto out;
            }
            *nl = '\0';
            lines[i] = p;
            p = nl + 1;
        }
    }
    for (i = 0; i < nlines; i++) {
        if (value_of(lines[i], "package") != NULL)
            npkg++;
        else if (value_of(lines[i], "depends") != NULL || value_of(lines[i], "conflicts") != NULL)
            nrel++;
    }
    if (npkg > SP_INDEX_PACKAGES_MAX) {
        sp_err(err, "index: more than %lu packages", SP_INDEX_PACKAGES_MAX);
        goto out;
    }
    idx->pkgs = calloc(npkg + 1, sizeof *idx->pkgs);
    idx->relations = calloc(nrel + 1, sizeof *idx->relations);
    if (idx->pkgs == NULL || idx->relations == NULL) {
        sp_err(err, "out of memory");
        goto out;
    }
    if (nlines < 2 || strcmp(lines[0], "format = 1") != 0) {
        sp_err(err, "index line 1: expected 'format = 1'");
        goto out;
    }
    if ((v = value_of(lines[1], "serial")) == NULL ||
        sp_parse_decimal(v, strlen(v), SERIAL_MAX, &idx->serial) != 0) {
        sp_err(err, "index line 2: expected 'serial = ' and a decimal");
        goto out;
    }
    at = 2;
    nrel = 0;
    while (at < nlines) {
        struct sp_index_pkg *p = &idx->pkgs[idx->npkgs];
        char *pv = (char *)value_of(lines[at], "package");
        char *space;
        size_t f;

        if (pv == NULL || (space = strchr(pv, ' ')) == NULL) {
            sp_err(err, "index line %lu: expected 'package = NAME VERSION'",
                   (unsigned long)(at + 1));
            goto out;
        }
        *space = '\0';
        p->name = pv;
        p->version = space + 1;
        if (!sp_name_valid(p->name, strlen(p->name)) ||
            !sp_version_valid(p->version, strlen(p->version))) {
            sp_err(err, "index line %lu: bad package name or version", (unsigned long)(at + 1));
            goto out;
        }
        if (idx->npkgs > 0) {
            const struct sp_index_pkg *q = &idx->pkgs[idx->npkgs - 1];
            int c = strcmp(q->name, p->name);

            if (c > 0 || (c == 0 && sp_version_compare(q->version, p->version) >= 0)) {
                sp_err(err, "index line %lu: packages are not sorted or repeat",
                       (unsigned long)(at + 1));
                goto out;
            }
        }
        at++;
        {
            char *fv = at < nlines ? (char *)value_of(lines[at], "file") : NULL;
            char *s1, *s2;

            if (fv == NULL || (s1 = strchr(fv, ' ')) == NULL ||
                (s2 = strchr(s1 + 1, ' ')) == NULL || strchr(s2 + 1, ' ') != NULL) {
                sp_err(err, "index line %lu: expected 'file = NAME SIZE SHA256'",
                       (unsigned long)(at + 1));
                goto out;
            }
            *s1 = '\0';
            *s2 = '\0';
            if (!filename_valid(fv, strlen(fv)) ||
                sp_parse_decimal(s1 + 1, strlen(s1 + 1), SP_PACKAGE_FILE_MAX, &p->size) != 0 ||
                strlen(s2 + 1) != 64 || sp_unhex(p->sha256, s2 + 1, 32) != 0) {
                sp_err(err, "index line %lu: bad file name, size or sha256",
                       (unsigned long)(at + 1));
                goto out;
            }
            p->filename = fv;
            at++;
        }
        for (f = 0; f < 2; f++) {
            const char *key = f == 0 ? "depends" : "conflicts";
            struct sp_relation *first = &idx->relations[nrel];
            size_t n = 0;

            while (at < nlines && (v = value_of(lines[at], key)) != NULL) {
                if (n == SP_RELATIONS_MAX ||
                    sp_relation_parse(v, &idx->relations[nrel]) != 0 ||
                    (n > 0 && strcmp(idx->relations[nrel - 1].text, v) >= 0)) {
                    sp_err(err, "index line %lu: bad, unsorted or repeated %s",
                           (unsigned long)(at + 1), key);
                    goto out;
                }
                nrel++;
                n++;
                at++;
            }
            if (f == 0) {
                p->depends = first;
                p->ndepends = n;
            } else {
                p->conflicts = first;
                p->nconflicts = n;
            }
        }
        idx->npkgs++;
    }
    rc = 0;
out:
    free(lines);
    if (rc != 0)
        sp_index_free(idx);
    return rc;
}

int sp_index_verify(const unsigned char *data, size_t len, const struct sp_keyring *ring,
                    const char **text, size_t *text_len, char *err)
{
    unsigned char *signed_bytes;
    unsigned long tlen;
    int ok;

    if (len < SP_HEADER_SIZE || memcmp(data, SP_INDEX_MAGIC, 8) != 0) {
        sp_err(err, "not an index file (bad magic or truncated header)");
        return -1;
    }
    tlen = load_le32(data + 8);
    if (tlen == 0 || tlen > SP_INDEX_MAX || len - SP_HEADER_SIZE != tlen) {
        sp_err(err, "index length %lu does not match the file", tlen);
        return -1;
    }
    if (!sp_keyring_has(ring, data + 12)) {
        sp_err(err, "index signed by an unknown key");
        return -1;
    }
    signed_bytes = malloc(SP_SIGNED_PREFIX + tlen);
    if (signed_bytes == NULL) {
        sp_err(err, "out of memory");
        return -1;
    }
    memcpy(signed_bytes, data, SP_SIGNED_PREFIX);
    memcpy(signed_bytes + SP_SIGNED_PREFIX, data + SP_HEADER_SIZE, tlen);
    ok = slop_ed25519_verify(data + 12, signed_bytes, SP_SIGNED_PREFIX + tlen, data + 44);
    free(signed_bytes);
    if (ok != 1) {
        sp_err(err, "bad index signature");
        return -1;
    }
    *text = (const char *)data + SP_HEADER_SIZE;
    *text_len = tlen;
    return 0;
}

/* ---- index building -------------------------------------------------------------- */

struct built {
    char *filename;
    struct sp_manifest m;
    unsigned long size;
    unsigned char sha256[32];
};

static int hash_file(int fd, unsigned long *size, unsigned char out[32])
{
    slop_sha256_ctx ctx;

    *size = 0;
    if (lseek(fd, 0, SEEK_SET) != 0)
        return -1;
    slop_sha256_init(&ctx);
    for (;;) {
        unsigned char chunk[65536];
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (n == 0)
            break;
        slop_sha256_update(&ctx, chunk, (size_t)n);
        *size += (unsigned long)n;
    }
    slop_sha256_final(&ctx, out);
    return 0;
}

static int add_relations(struct sp_buf *b, const char *key, const struct sp_relation *r,
                         size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        if (sp_buf_appendf(b, "%s = ", key) != 0 || sp_buf_appends(b, r[i].text) != 0 ||
            sp_buf_appends(b, "\n") != 0)
            return -1;
    return 0;
}

int sp_index_build(const char *secret_path, unsigned long serial, const char *out_path,
                   const char *dir, char *err)
{
    struct built *items = NULL;
    size_t count = 0, i, j;
    struct sp_buf text = {0};
    unsigned char seed[32], header[SP_HEADER_SIZE];
    struct dirent *entry;
    DIR *listing = NULL;
    int dirfd = -1, fd = -1, have_seed = 0, rc = -1;

    if (serial > SERIAL_MAX) {
        sp_err(err, "serial too large");
        return -1;
    }
    if (sp_key_read(secret_path, seed, 1, err) != 0)
        return -1;
    have_seed = 1;
    dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0 || (listing = fdopendir(dirfd)) == NULL) {
        sp_err(err, "%s: %s", dir, strerror(errno));
        goto out;
    }
    errno = 0;
    while ((entry = readdir(listing)) != NULL) {
        const char *name = entry->d_name;
        size_t len = strlen(name);
        char path[SP_PATH_MAX + 300];
        struct sp_keyring own;
        struct sp_package pkg;
        struct built *grown;
        unsigned char hdr[SP_HEADER_SIZE];
        int pfd;

        if (len < 7 || strcmp(name + len - 6, ".slpkg") != 0)
            continue;
        if (!filename_valid(name, len)) {
            sp_err(err, "%s: not a valid repository file name", name);
            goto out;
        }
        (void)snprintf(path, sizeof path, "%s/%s", dir, name);
        pfd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (pfd < 0 || sp_read_full(pfd, hdr, sizeof hdr) != 0) {
            sp_err(err, "%s: cannot read the package header", path);
            if (pfd >= 0)
                (void)close(pfd);
            goto out;
        }
        own.count = 1;
        memcpy(own.keys[0], hdr + 12, 32);
        if (sp_package_open(path, &own, &pkg, err) != 0) {
            (void)close(pfd);
            goto out;
        }
        if (sp_package_check_payload(&pkg, err) != 0) {
            sp_package_close(&pkg);
            (void)close(pfd);
            goto out;
        }
        grown = realloc(items, (count + 1) * sizeof *items);
        if (grown == NULL) {
            sp_package_close(&pkg);
            (void)close(pfd);
            sp_err(err, "out of memory");
            goto out;
        }
        items = grown;
        items[count].filename = strdup(name);
        if (items[count].filename == NULL || hash_file(pfd, &items[count].size,
                                                       items[count].sha256) != 0) {
            free(items[count].filename);
            sp_package_close(&pkg);
            (void)close(pfd);
            sp_err(err, "%s: cannot hash", path);
            goto out;
        }
        (void)close(pfd);
        items[count].m = pkg.manifest;
        memset(&pkg.manifest, 0, sizeof pkg.manifest); /* moved into items */
        sp_package_close(&pkg);
        count++;
        errno = 0;
    }
    /* Sort by name, then version. */
    for (i = 1; i < count; i++) {
        struct built x = items[i];

        for (j = i; j > 0; j--) {
            int c = strcmp(items[j - 1].m.name, x.m.name);

            if (c < 0 || (c == 0 && sp_version_compare(items[j - 1].m.version, x.m.version) < 0))
                break;
            items[j] = items[j - 1];
        }
        items[j] = x;
    }
    if (sp_buf_appendf(&text, "format = 1\nserial = %lu\n", serial) != 0)
        goto oom;
    for (i = 0; i < count; i++) {
        char hex[65];

        if (i > 0 && strcmp(items[i - 1].m.name, items[i].m.name) == 0 &&
            strcmp(items[i - 1].m.version, items[i].m.version) == 0) {
            sp_err(err, "%s %s is in the directory twice", items[i].m.name, items[i].m.version);
            goto out;
        }
        sp_hex(hex, items[i].sha256, 32);
        if (sp_buf_appendf(&text, "package = %s %s\n", items[i].m.name, items[i].m.version) != 0 ||
            sp_buf_appendf(&text, "file = %s %lu %s\n", items[i].filename, items[i].size, hex) != 0 ||
            add_relations(&text, "depends", items[i].m.depends, items[i].m.ndepends) != 0 ||
            add_relations(&text, "conflicts", items[i].m.conflicts, items[i].m.nconflicts) != 0)
            goto oom;
    }
    {
        struct sp_index check;
        char why[SP_ERR_SIZE];

        if (sp_index_parse(text.data, text.len, &check, why) != 0) {
            sp_err(err, "%s", why);
            goto out;
        }
        sp_index_free(&check);
    }
    {
        unsigned char *signed_bytes = malloc(SP_SIGNED_PREFIX + text.len);

        if (signed_bytes == NULL)
            goto oom;
        memcpy(header, SP_INDEX_MAGIC, 8);
        header[8] = (unsigned char)text.len;
        header[9] = (unsigned char)(text.len >> 8);
        header[10] = (unsigned char)(text.len >> 16);
        header[11] = (unsigned char)(text.len >> 24);
        slop_ed25519_public_key(seed, header + 12);
        memcpy(signed_bytes, header, SP_SIGNED_PREFIX);
        memcpy(signed_bytes + SP_SIGNED_PREFIX, text.data, text.len);
        slop_ed25519_sign(seed, signed_bytes, SP_SIGNED_PREFIX + text.len, header + 44);
        free(signed_bytes);
    }
    fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
              0644);
    if (fd < 0 || sp_write_full(fd, header, sizeof header) != 0 ||
        sp_write_full(fd, text.data, text.len) != 0 || fsync(fd) != 0) {
        sp_err(err, "%s: %s", out_path, strerror(errno));
        if (fd >= 0) {
            (void)close(fd);
            (void)unlink(out_path);
        }
        fd = -1;
        goto out;
    }
    (void)close(fd);
    rc = 0;
    goto out;
oom:
    sp_err(err, "out of memory");
out:
    if (have_seed)
        slop_wipe(seed, sizeof seed);
    if (listing != NULL)
        (void)closedir(listing);
    else if (dirfd >= 0)
        (void)close(dirfd);
    for (i = 0; i < count; i++) {
        free(items[i].filename);
        sp_manifest_free(&items[i].m);
    }
    free(items);
    sp_buf_free(&text);
    return rc;
}

/* ---- repos.conf ------------------------------------------------------------------ */

static int repo_name_valid(const char *name)
{
    size_t i, len = strlen(name);

    if (len == 0 || len > SP_REPO_NAME_MAX)
        return 0;
    for (i = 0; i < len; i++)
        if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') ||
              name[i] == '-'))
            return 0;
    return 1;
}

static int url_valid(const char *url, size_t len)
{
    size_t i;

    if (len > SP_URL_MAX)
        return 0;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)url[i];

        if (c <= 0x20 || c >= 0x7f || strchr("\"<>\\^`{|}#?%", c) != NULL)
            return 0;
    }
    if (strncmp(url, "file:///", 8) == 0)
        return strstr(url, "/../") == NULL && strstr(url, "/./") == NULL &&
               strstr(url, "//") == url + 5;
    if (strncmp(url, "http://", 7) == 0)
        return len > 7 && url[7] != '/';
    return 0;
}

int sp_repos_load(const char *conf_path, struct sp_repos *repos, char *err)
{
    struct sp_buf data = {0};
    struct stat st;
    char *p;
    size_t lineno = 0;
    int fd;

    memset(repos, 0, sizeof *repos);
    fd = open(conf_path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        sp_err(err, "%s: %s", conf_path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        !(st.st_uid == 0 || st.st_uid == geteuid()) || (st.st_mode & 022) != 0) {
        sp_err(err, "%s: not a regular file with a safe owner and mode", conf_path);
        (void)close(fd);
        return -1;
    }
    (void)close(fd);
    if (sp_read_file(conf_path, 65536, &data, err) != 0)
        return -1;
    if (strlen(data.data) != data.len || (data.len > 0 && data.data[data.len - 1] != '\n')) {
        sp_err(err, "%s: a NUL byte or no final newline", conf_path);
        sp_buf_free(&data);
        return -1;
    }
    p = data.data;
    while (*p != '\0') {
        char *nl = strchr(p, '\n');
        char *line = p, *name, *space;
        struct sp_repo *r;
        size_t k;

        *nl = '\0';
        p = nl + 1;
        lineno++;
        if (line[0] == '\0' || line[0] == '#')
            continue;
        if (strncmp(line, "repo = ", 7) != 0 || (space = strchr(line + 7, ' ')) == NULL) {
            sp_err(err, "%s:%lu: expected 'repo = NAME URL'", conf_path, (unsigned long)lineno);
            goto fail;
        }
        name = line + 7;
        *space = '\0';
        if (!repo_name_valid(name)) {
            sp_err(err, "%s:%lu: bad repository name", conf_path, (unsigned long)lineno);
            goto fail;
        }
        if (!url_valid(space + 1, strlen(space + 1))) {
            sp_err(err, "%s:%lu: bad URL (file:///PATH or http://HOST[:PORT]/PATH)", conf_path,
                   (unsigned long)lineno);
            goto fail;
        }
        for (k = 0; k < repos->count; k++) {
            if (strcmp(repos->repos[k].name, name) == 0) {
                sp_err(err, "%s:%lu: repository %s repeats", conf_path, (unsigned long)lineno,
                       name);
                goto fail;
            }
        }
        if (repos->count == SP_REPOS_MAX) {
            sp_err(err, "%s:%lu: more than %d repositories", conf_path, (unsigned long)lineno,
                   SP_REPOS_MAX);
            goto fail;
        }
        r = &repos->repos[repos->count++];
        strcpy(r->name, name);
        strcpy(r->url, space + 1);
    }
    sp_buf_free(&data);
    return 0;
fail:
    sp_buf_free(&data);
    return -1;
}

void sp_repos_free(struct sp_repos *repos)
{
    size_t i;

    for (i = 0; i < repos->count; i++)
        sp_index_free(&repos->repos[i].index);
    repos->count = 0;
}

static int load_stored(int reposfd, struct sp_repo *r, size_t index,
                       const struct sp_keyring *ring, struct sp_buf *raw, char *err)
{
    const char *text;
    size_t tlen, i;
    char why[SP_ERR_SIZE];

    if (sp_db_read_file(reposfd, r->name, SP_INDEX_MAX + SP_HEADER_SIZE, raw, err) != 0)
        return errno == ENOENT ? 1 : -1;
    if (sp_index_verify((const unsigned char *)raw->data, raw->len, ring, &text, &tlen,
                        why) != 0 ||
        sp_index_parse(text, tlen, &r->index, why) != 0) {
        sp_err(err, "stored index of %s: %s", r->name, why);
        return -1;
    }
    for (i = 0; i < r->index.npkgs; i++)
        r->index.pkgs[i].repo = index;
    r->loaded = 1;
    return 0;
}

int sp_repos_load_indexes(struct sp_db *db, struct sp_repos *repos,
                          const struct sp_keyring *ring, char *err)
{
    struct sp_buf raw = {0};
    size_t i;
    int reposfd;

    if (db->dbfd < 0)
        return 0;
    reposfd = sp_tree_open_dir(db->dbfd, "repos", 0, err);
    if (reposfd < 0)
        return errno == ENOENT ? 0 : -1;
    for (i = 0; i < repos->count; i++) {
        if (load_stored(reposfd, &repos->repos[i], i, ring, &raw, err) < 0) {
            sp_buf_free(&raw);
            (void)close(reposfd);
            return -1;
        }
    }
    sp_buf_free(&raw);
    (void)close(reposfd);
    return 0;
}

/* Read the whole of an open file into memory (bounded). */
static int slurp(int fd, unsigned long max, struct sp_buf *out)
{
    out->len = 0;
    if (lseek(fd, 0, SEEK_SET) != 0 || sp_buf_append(out, "", 0) != 0)
        return -1;
    for (;;) {
        char chunk[65536];
        ssize_t n = read(fd, chunk, sizeof chunk);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 || out->len + (size_t)(n > 0 ? n : 0) > max)
            return -1;
        if (n == 0)
            return 0;
        if (sp_buf_append(out, chunk, (size_t)n) != 0)
            return -1;
    }
}

int sp_update(struct sp_db *db, struct sp_repos *repos, const struct sp_keyring *ring,
              char *err)
{
    struct sp_buf got = {0}, old = {0};
    size_t i;
    int reposfd, rc = -1;

    reposfd = sp_tree_open_dir(db->dbfd, "repos", 1, err);
    if (reposfd < 0)
        return -1;
    for (i = 0; i < repos->count; i++) {
        struct sp_repo *r = &repos->repos[i];
        char tmpname[SP_REPO_NAME_MAX + 16];
        struct sp_index fresh, stored;
        const char *text, *otext;
        size_t tlen, otlen;
        char why[SP_ERR_SIZE];
        int fd, have_old;

        (void)snprintf(tmpname, sizeof tmpname, "%s.download", r->name);
        (void)unlinkat(reposfd, tmpname, 0);
        fd = openat(reposfd, tmpname, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) {
            sp_err(err, "%s: %s", r->name, strerror(errno));
            goto out;
        }
        if (sp_fetch(r->url, "index.slpidx", fd, SP_INDEX_MAX + SP_HEADER_SIZE, why) < 0 ||
            slurp(fd, SP_INDEX_MAX + SP_HEADER_SIZE, &got) != 0) {
            (void)close(fd);
            (void)unlinkat(reposfd, tmpname, 0);
            sp_err(err, "%s: %s", r->name, why);
            goto out;
        }
        (void)close(fd);
        (void)unlinkat(reposfd, tmpname, 0);
        if (sp_index_verify((const unsigned char *)got.data, got.len, ring, &text, &tlen,
                            why) != 0 ||
            sp_index_parse(text, tlen, &fresh, why) != 0) {
            sp_err(err, "%s: %s", r->name, why);
            goto out;
        }
        have_old = sp_db_read_file(reposfd, r->name, SP_INDEX_MAX + SP_HEADER_SIZE, &old,
                                   why) == 0;
        if (!have_old && errno != ENOENT) {
            sp_index_free(&fresh);
            sp_err(err, "%s: %s", r->name, why);
            goto out;
        }
        if (have_old) {
            if (sp_index_verify((const unsigned char *)old.data, old.len, ring, &otext,
                                &otlen, why) != 0 ||
                sp_index_parse(otext, otlen, &stored, why) != 0) {
                sp_index_free(&fresh);
                sp_err(err, "stored index of %s: %s", r->name, why);
                goto out;
            }
            if (fresh.serial < stored.serial) {
                sp_err(err, "%s: index serial %lu is older than the stored %lu (rollback "
                       "refused)", r->name, fresh.serial, stored.serial);
                sp_index_free(&fresh);
                sp_index_free(&stored);
                goto out;
            }
            if (fresh.serial == stored.serial &&
                (otlen != tlen || memcmp(otext, text, tlen) != 0)) {
                sp_err(err, "%s: index serial %lu is unchanged but its contents differ",
                       r->name, fresh.serial);
                sp_index_free(&fresh);
                sp_index_free(&stored);
                goto out;
            }
            sp_index_free(&stored);
        }
        printf("%s: serial %lu, %lu packages%s\n", r->name, fresh.serial,
               (unsigned long)fresh.npkgs, have_old && old.len == got.len &&
                                                   memcmp(old.data, got.data, got.len) == 0
                                               ? " (unchanged)"
                                               : "");
        sp_index_free(&fresh);
        if (sp_db_stage(db, reposfd, r->name, got.data, got.len, err) != 0)
            goto out;
        {
            char staged[SP_REPO_NAME_MAX + 16];

            (void)snprintf(staged, sizeof staged, "%s.slpkg-new", r->name);
            if (renameat(reposfd, staged, reposfd, r->name) != 0 ||
                sp_fsync_dir(reposfd) != 0) {
                sp_err(err, "%s: %s", r->name, strerror(errno));
                goto out;
            }
        }
    }
    rc = 0;
out:
    sp_buf_free(&got);
    sp_buf_free(&old);
    (void)close(reposfd);
    return rc;
}
