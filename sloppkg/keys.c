/*
 * Ed25519 key files and the trusted keyring (docs/SLOPPKG.md §5).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

/* Owned by root or the caller, and not writable by group or others. */
static int trusted_owner_mode(const struct stat *st)
{
    return (st->st_uid == 0 || st->st_uid == geteuid()) && (st->st_mode & 022) == 0;
}

static int parse_key_text(const char *text, size_t len, unsigned char key[32])
{
    if (len != 65 || text[64] != '\n')
        return -1;
    return sp_unhex(key, text, 32);
}

static int read_key_fd(int fd, const char *what, unsigned char key[32], int secret,
                       char *err)
{
    struct stat st;
    char text[66];
    ssize_t n;

    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        sp_err(err, "%s: not a regular file", what);
        return -1;
    }
    if (secret ? (st.st_mode & 077) != 0 || st.st_uid != geteuid()
               : !trusted_owner_mode(&st)) {
        sp_err(err, "%s: unsafe owner or mode %04o", what, (unsigned int)(st.st_mode & 07777));
        return -1;
    }
    n = read(fd, text, sizeof text);
    if (n < 0) {
        sp_err(err, "%s: %s", what, strerror(errno));
        return -1;
    }
    if (parse_key_text(text, (size_t)n, key) != 0) {
        sp_err(err, "%s: not a key file (64 lowercase hex digits and a newline)", what);
        return -1;
    }
    return 0;
}

int sp_key_read(const char *path, unsigned char key[32], int secret, char *err)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    int rc;

    if (fd < 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        return -1;
    }
    rc = read_key_fd(fd, path, key, secret, err);
    (void)close(fd);
    return rc;
}

int sp_keyring_load(const char *dir, struct sp_keyring *ring, char *err)
{
    struct stat st;
    struct dirent *entry;
    DIR *listing;
    int fd;

    ring->count = 0;
    fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        sp_err(err, "%s: %s", dir, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !trusted_owner_mode(&st)) {
        sp_err(err, "%s: unsafe owner or mode of the key directory", dir);
        (void)close(fd);
        return -1;
    }
    listing = fdopendir(fd);
    if (listing == NULL) {
        sp_err(err, "%s: %s", dir, strerror(errno));
        (void)close(fd);
        return -1;
    }
    errno = 0;
    while ((entry = readdir(listing)) != NULL) {
        size_t len = strlen(entry->d_name);
        char what[SP_PATH_MAX + 300];
        int keyfd;

        if (entry->d_name[0] == '.' || len < 5 ||
            strcmp(entry->d_name + len - 4, ".pub") != 0)
            continue;
        (void)snprintf(what, sizeof what, "%s/%s", dir, entry->d_name);
        if (ring->count == SP_KEYS_MAX) {
            sp_err(err, "%s: more than %d trusted keys", dir, SP_KEYS_MAX);
            (void)closedir(listing);
            return -1;
        }
        keyfd = openat(fd, entry->d_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (keyfd < 0) {
            sp_err(err, "%s: %s", what, strerror(errno));
            (void)closedir(listing);
            return -1;
        }
        if (read_key_fd(keyfd, what, ring->keys[ring->count], 0, err) != 0) {
            (void)close(keyfd);
            (void)closedir(listing);
            return -1;
        }
        (void)close(keyfd);
        ring->count++;
        errno = 0;
    }
    if (errno != 0) {
        sp_err(err, "%s: %s", dir, strerror(errno));
        (void)closedir(listing);
        return -1;
    }
    (void)closedir(listing);
    return 0;
}

int sp_keyring_has(const struct sp_keyring *ring, const unsigned char *key)
{
    size_t i;

    for (i = 0; i < ring->count; i++)
        if (memcmp(ring->keys[i], key, 32) == 0)
            return 1;
    return 0;
}

static int write_key_file(const char *path, const unsigned char key[32], mode_t mode,
                          char *err)
{
    char text[66];
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);

    if (fd < 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        return -1;
    }
    sp_hex(text, key, 32);
    text[64] = '\n';
    if (fchmod(fd, mode) != 0 || sp_write_full(fd, text, 65) != 0 || fsync(fd) != 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        slop_wipe(text, sizeof text);
        (void)close(fd);
        (void)unlink(path);
        return -1;
    }
    slop_wipe(text, sizeof text);
    if (close(fd) != 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        (void)unlink(path);
        return -1;
    }
    return 0;
}

int sp_keygen(const char *secret_path, const char *public_path, char *err)
{
    unsigned char seed[32], public_key[32];

    if (slop_getrandom(seed, sizeof seed) != 0) {
        sp_err(err, "getrandom: %s", strerror(errno));
        return -1;
    }
    slop_ed25519_public_key(seed, public_key);
    if (write_key_file(secret_path, seed, 0600, err) != 0) {
        slop_wipe(seed, sizeof seed);
        return -1;
    }
    slop_wipe(seed, sizeof seed);
    if (write_key_file(public_path, public_key, 0644, err) != 0) {
        (void)unlink(secret_path);
        return -1;
    }
    return 0;
}
