/*
 * Reading a .slpkg file (docs/SLOPPKG.md §1): header, trusted key, signature, then
 * the manifest, then the payload in entry order with every file's SHA-256 checked.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sloppkg.h"

static unsigned long load_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

void sp_package_close(struct sp_package *pkg)
{
    if (pkg->fd >= 0)
        (void)close(pkg->fd);
    pkg->fd = -1;
    sp_manifest_free(&pkg->manifest);
}

int sp_package_open(const char *path, const struct sp_keyring *ring,
                    struct sp_package *pkg, char *err)
{
    unsigned char header[SP_HEADER_SIZE];
    unsigned char *signed_bytes = NULL;
    unsigned long manifest_len;
    struct stat st;
    char keyhex[65];

    memset(pkg, 0, sizeof *pkg);
    pkg->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (pkg->fd < 0) {
        sp_err(err, "%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(pkg->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        sp_err(err, "%s: not a regular file", path);
        goto fail;
    }
    if ((unsigned long)st.st_size < SP_HEADER_SIZE ||
        sp_read_full(pkg->fd, header, sizeof header) != 0) {
        sp_err(err, "%s: truncated header", path);
        goto fail;
    }
    if (memcmp(header, SP_MAGIC, SP_MAGIC_SIZE) != 0) {
        sp_err(err, "%s: not a format 1 .slpkg file (bad magic)", path);
        goto fail;
    }
    manifest_len = load_le32(header + 8);
    if (manifest_len == 0 || manifest_len > SP_MANIFEST_MAX) {
        sp_err(err, "%s: manifest length %lu is outside 1..1048576", path, manifest_len);
        goto fail;
    }
    if ((unsigned long)st.st_size - SP_HEADER_SIZE < manifest_len) {
        sp_err(err, "%s: truncated manifest", path);
        goto fail;
    }
    memcpy(pkg->signer, header + 12, sizeof pkg->signer);
    if (!sp_keyring_has(ring, pkg->signer)) {
        sp_hex(keyhex, pkg->signer, 32);
        sp_err(err, "%s: signed by an unknown key %.16s...", path, keyhex);
        goto fail;
    }
    signed_bytes = malloc(SP_SIGNED_PREFIX + manifest_len);
    if (signed_bytes == NULL) {
        sp_err(err, "out of memory");
        goto fail;
    }
    memcpy(signed_bytes, header, SP_SIGNED_PREFIX);
    if (sp_read_full(pkg->fd, signed_bytes + SP_SIGNED_PREFIX, manifest_len) != 0) {
        sp_err(err, "%s: truncated manifest", path);
        goto fail;
    }
    if (slop_ed25519_verify(pkg->signer, signed_bytes, SP_SIGNED_PREFIX + manifest_len,
                            header + 44) != 1) {
        sp_err(err, "%s: bad signature", path);
        goto fail;
    }
    {
        char why[SP_ERR_SIZE];

        if (sp_manifest_parse((const char *)signed_bytes + SP_SIGNED_PREFIX, manifest_len,
                              &pkg->manifest, why) != 0) {
            sp_err(err, "%s: %s", path, why);
            goto fail;
        }
    }
    free(signed_bytes);
    signed_bytes = NULL;
    {
        unsigned long expected = SP_HEADER_SIZE + manifest_len + pkg->manifest.payload_size;

        if ((unsigned long)st.st_size < expected) {
            sp_err(err, "%s: truncated payload (%lu of %lu bytes)", path,
                   (unsigned long)st.st_size, expected);
            goto fail;
        }
        if ((unsigned long)st.st_size > expected) {
            sp_err(err, "%s: trailing data after the payload", path);
            goto fail;
        }
    }
    pkg->next_entry = 0;
    return 0;
fail:
    free(signed_bytes);
    sp_package_close(pkg);
    return -1;
}

int sp_package_copy(struct sp_package *pkg, size_t index, int out, char *err)
{
    const struct sp_entry *e;
    unsigned char digest[SLOP_SHA256_DIGEST_SIZE];
    slop_sha256_ctx ctx;
    unsigned long left;
    size_t i;

    if (index >= pkg->manifest.nentries || index < pkg->next_entry ||
        pkg->manifest.entries[index].type == SP_ENTRY_DIR) {
        sp_err(err, "internal error: payload entries must be read in order");
        return -1;
    }
    /* Skip (hash and discard) any file entries before `index`. */
    for (i = pkg->next_entry; i < index; i++) {
        if (pkg->manifest.entries[i].type != SP_ENTRY_DIR) {
            pkg->next_entry = i;
            if (sp_package_copy(pkg, i, -1, err) != 0)
                return -1;
        }
    }
    e = &pkg->manifest.entries[index];
    slop_sha256_init(&ctx);
    left = e->size;
    while (left > 0) {
        unsigned char chunk[65536];
        size_t take = left < sizeof chunk ? (size_t)left : sizeof chunk;

        if (sp_read_full(pkg->fd, chunk, take) != 0) {
            sp_err(err, "%s: payload read failed: %s", e->path, strerror(errno));
            return -1;
        }
        slop_sha256_update(&ctx, chunk, take);
        if (out >= 0 && sp_write_full(out, chunk, take) != 0) {
            sp_err(err, "%s: write failed: %s", e->path, strerror(errno));
            return -1;
        }
        left -= take;
    }
    slop_sha256_final(&ctx, digest);
    pkg->next_entry = index + 1;
    if (memcmp(digest, e->sha256, sizeof digest) != 0) {
        sp_err(err, "%s: SHA-256 mismatch", e->path);
        return -1;
    }
    return 0;
}

int sp_package_check_payload(struct sp_package *pkg, char *err)
{
    size_t i;

    for (i = pkg->next_entry; i < pkg->manifest.nentries; i++)
        if (pkg->manifest.entries[i].type != SP_ENTRY_DIR &&
            sp_package_copy(pkg, i, -1, err) != 0)
            return -1;
    return 0;
}
