/*
 * sloppkg command line (docs/SLOPPKG.md §6).
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "sloppkg.h"

#define KEYS_SUBDIR "/etc/slop/pkg/keys"

static const char *root = "/";

static void usage(void)
{
    fputs("usage: sloppkg [--root DIR] COMMAND ...\n"
          "  keygen SECRET PUBLIC\n"
          "  build -k SECRET -o OUT SPEC DIR\n"
          "  verify FILE...\n"
          "  info FILE\n"
          "  vercmp VERSION VERSION\n",
          stderr);
}

static int fail(const char *err)
{
    fprintf(stderr, "sloppkg: %s\n", err);
    return 1;
}

/* ROOT joined with an absolute subpath; "/" + "/etc" gives "/etc". */
static int root_path(char *out, size_t size, const char *sub)
{
    size_t rlen = strlen(root);
    int n;

    while (rlen > 1 && root[rlen - 1] == '/')
        rlen--;
    if (rlen == 1 && root[0] == '/')
        rlen = 0;
    n = snprintf(out, size, "%.*s%s", (int)rlen, root, sub);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

static int load_keys(struct sp_keyring *ring, char *err)
{
    char dir[SP_PATH_MAX + 64];

    if (root_path(dir, sizeof dir, KEYS_SUBDIR) != 0) {
        sp_err(err, "--root path too long");
        return -1;
    }
    return sp_keyring_load(dir, ring, err);
}

static int cmd_verify(int argc, char **argv)
{
    struct sp_keyring ring;
    char err[SP_ERR_SIZE];
    int i, status = 0;

    if (argc < 1) {
        usage();
        return 2;
    }
    if (load_keys(&ring, err) != 0)
        return fail(err);
    for (i = 0; i < argc; i++) {
        struct sp_package pkg;

        if (sp_package_open(argv[i], &ring, &pkg, err) != 0) {
            status = fail(err);
            continue;
        }
        if (sp_package_check_payload(&pkg, err) != 0) {
            sp_package_close(&pkg);
            fprintf(stderr, "sloppkg: %s: %s\n", argv[i], err);
            status = 1;
            continue;
        }
        printf("%s: OK %s %s\n", argv[i], pkg.manifest.name, pkg.manifest.version);
        sp_package_close(&pkg);
    }
    return status;
}

static int cmd_info(int argc, char **argv)
{
    struct sp_keyring ring;
    struct sp_package pkg;
    char err[SP_ERR_SIZE];
    char keyhex[65];

    if (argc != 1) {
        usage();
        return 2;
    }
    if (load_keys(&ring, err) != 0)
        return fail(err);
    if (sp_package_open(argv[0], &ring, &pkg, err) != 0)
        return fail(err);
    sp_hex(keyhex, pkg.signer, 32);
    printf("signer = %s\n", keyhex);
    fwrite(pkg.manifest.raw, 1, pkg.manifest.text_len, stdout);
    sp_package_close(&pkg);
    return 0;
}

static int cmd_build(int argc, char **argv)
{
    const char *secret = NULL, *out = NULL;
    char err[SP_ERR_SIZE];
    int i = 0;

    while (i < argc && argv[i][0] == '-') {
        if (strcmp(argv[i], "-k") == 0 && i + 1 < argc) {
            secret = argv[i + 1];
            i += 2;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out = argv[i + 1];
            i += 2;
        } else {
            usage();
            return 2;
        }
    }
    if (secret == NULL || out == NULL || argc - i != 2) {
        usage();
        return 2;
    }
    if (sp_build(secret, out, argv[i], argv[i + 1], err) != 0)
        return fail(err);
    return 0;
}

int main(int argc, char **argv)
{
    char err[SP_ERR_SIZE];
    int i = 1;

    if (i + 1 < argc && strcmp(argv[i], "--root") == 0) {
        root = argv[i + 1];
        if (root[0] == '\0') {
            usage();
            return 2;
        }
        i += 2;
    }
    if (i >= argc) {
        usage();
        return 2;
    }
    if (strcmp(argv[i], "keygen") == 0) {
        if (argc - i != 3) {
            usage();
            return 2;
        }
        if (sp_keygen(argv[i + 1], argv[i + 2], err) != 0)
            return fail(err);
        return 0;
    }
    if (strcmp(argv[i], "build") == 0)
        return cmd_build(argc - i - 1, argv + i + 1);
    if (strcmp(argv[i], "verify") == 0)
        return cmd_verify(argc - i - 1, argv + i + 1);
    if (strcmp(argv[i], "info") == 0)
        return cmd_info(argc - i - 1, argv + i + 1);
    if (strcmp(argv[i], "vercmp") == 0) {
        int c;

        if (argc - i != 3) {
            usage();
            return 2;
        }
        if (!sp_version_valid(argv[i + 1], strlen(argv[i + 1])) ||
            !sp_version_valid(argv[i + 2], strlen(argv[i + 2]))) {
            fprintf(stderr, "sloppkg: not a valid version\n");
            return 1;
        }
        c = sp_version_compare(argv[i + 1], argv[i + 2]);
        puts(c < 0 ? "<" : c > 0 ? ">" : "=");
        return 0;
    }
    usage();
    return 2;
}
