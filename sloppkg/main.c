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
          "  vercmp VERSION VERSION\n"
          "  index -k SECRET -s SERIAL -o OUT DIR\n"
          "  update\n"
          "  available\n"
          "  install FILE...|NAME...\n"
          "  upgrade [FILE...|NAME...]\n"
          "  remove NAME...\n"
          "  recover\n"
          "  list\n"
          "  files NAME\n"
          "  owner PATH\n",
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

static int is_file_arg(const char *arg)
{
    size_t len = strlen(arg);

    return strchr(arg, '/') != NULL || (len >= 6 && strcmp(arg + len - 6, ".slpkg") == 0);
}

static int load_repos(struct sp_repos *repos, char *err)
{
    char conf[SP_PATH_MAX + 64];

    if (root_path(conf, sizeof conf, "/etc/slop/pkg/repos.conf") != 0) {
        sp_err(err, "--root path too long");
        return -1;
    }
    return sp_repos_load(conf, repos, err);
}

static int cmd_repo(const char *cmd, int argc, char **argv)
{
    static struct sp_repos repos;
    struct sp_keyring ring;
    struct sp_db db;
    char err[SP_ERR_SIZE];
    int i, files = 0, rc;
    int upgrade = strcmp(cmd, "upgrade") == 0;

    for (i = 0; i < argc; i++)
        files += is_file_arg(argv[i]);
    if (files != 0 && files != argc) {
        fputs("sloppkg: give either package files or package names, not both\n", stderr);
        return 2;
    }
    if (load_keys(&ring, err) != 0 || load_repos(&repos, err) != 0)
        return fail(err);
    if (sp_db_open(root, strcmp(cmd, "available") == 0 ? SP_DB_READ : SP_DB_WRITE, &db,
                   err) != 0) {
        sp_repos_free(&repos);
        return fail(err);
    }
    if (strcmp(cmd, "update") == 0) {
        rc = repos.count == 0 ? (sp_err(err, "no repositories in repos.conf"), -1)
                              : sp_update(&db, &repos, &ring, err);
    } else if (sp_repos_load_indexes(&db, &repos, &ring, err) != 0) {
        rc = -1;
    } else if (strcmp(cmd, "available") == 0) {
        size_t a, k;

        for (a = 0; a < repos.count; a++)
            for (k = 0; k < repos.repos[a].index.npkgs; k++)
                printf("%s %s %s\n", repos.repos[a].index.pkgs[k].name,
                       repos.repos[a].index.pkgs[k].version, repos.repos[a].name);
        rc = 0;
    } else {
        rc = sp_install_names(&db, &repos, &ring, argv, (size_t)argc, upgrade, err);
    }
    sp_db_close(&db);
    sp_repos_free(&repos);
    return rc == 0 ? 0 : fail(err);
}

static int cmd_change(const char *cmd, int argc, char **argv)
{
    struct sp_keyring ring;
    struct sp_db db;
    char err[SP_ERR_SIZE];
    int i, status = 0;
    int remove = strcmp(cmd, "remove") == 0;
    int recover = strcmp(cmd, "recover") == 0;

    if (recover ? argc != 0 : argc < 1) {
        usage();
        return 2;
    }
    if (!remove && !recover && load_keys(&ring, err) != 0)
        return fail(err);
    if (sp_db_open(root, SP_DB_WRITE, &db, err) != 0)
        return fail(err);
    for (i = 0; i < argc; i++) {
        int rc = remove ? sp_remove(&db, argv[i], err)
                        : sp_install(&db, argv[i], &ring, strcmp(cmd, "upgrade") == 0, err);

        if (rc != 0) {
            status = fail(err);
            break;
        }
        /* Reload so the next package sees this one. */
        sp_db_close(&db);
        if (i + 1 < argc && sp_db_open(root, SP_DB_WRITE, &db, err) != 0)
            return fail(err);
    }
    if (status != 0 || argc == 0)
        sp_db_close(&db);
    return status;
}

static int open_read(struct sp_db *db, char *err)
{
    if (sp_db_open(root, SP_DB_READ, db, err) != 0)
        return -1;
    if (sp_db_journal_pending(db))
        fputs("sloppkg: an interrupted transaction is pending; the next install, upgrade,"
              " remove or recover completes or rolls it back\n",
              stderr);
    return 0;
}

static int cmd_query(const char *cmd, int argc, char **argv)
{
    struct sp_db db;
    char err[SP_ERR_SIZE];
    size_t i;
    int status = 0;

    if (strcmp(cmd, "list") == 0 ? argc != 0 : argc != 1) {
        usage();
        return 2;
    }
    if (open_read(&db, err) != 0)
        return fail(err);
    if (strcmp(cmd, "list") == 0) {
        for (i = 0; i < db.npkgs; i++)
            printf("%s %s\n", db.pkgs[i].manifest.name, db.pkgs[i].manifest.version);
    } else if (strcmp(cmd, "files") == 0) {
        const struct sp_installed *pkg = sp_db_find(&db, argv[0]);

        if (pkg == NULL) {
            fprintf(stderr, "sloppkg: %s is not installed\n", argv[0]);
            status = 1;
        } else {
            for (i = 0; i < pkg->manifest.nentries; i++)
                printf("/%s%s\n", pkg->manifest.entries[i].path,
                       pkg->manifest.entries[i].type == SP_ENTRY_DIR ? "/" : "");
        }
    } else {
        const char *path = argv[0];
        char clean[SP_PATH_MAX + 1];
        size_t len, found = 0;

        while (*path == '/')
            path++;
        len = strlen(path);
        while (len > 0 && path[len - 1] == '/')
            len--;
        if (len > SP_PATH_MAX || sp_path_problem(path, len) != NULL) {
            fprintf(stderr, "sloppkg: %s: not a valid package path\n", argv[0]);
            sp_db_close(&db);
            return 1;
        }
        memcpy(clean, path, len);
        clean[len] = '\0';
        for (i = 0; i < db.npkgs; i++) {
            if (sp_manifest_find(&db.pkgs[i].manifest, clean, len) >= 0) {
                printf("%s%s", found == 0 ? "" : " ", db.pkgs[i].manifest.name);
                found++;
            }
        }
        if (found == 0) {
            fprintf(stderr, "sloppkg: /%s is not owned by any package\n", clean);
            status = 1;
        } else {
            putchar('\n');
        }
    }
    sp_db_close(&db);
    return status;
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
    if (strcmp(argv[i], "update") == 0 || strcmp(argv[i], "available") == 0) {
        if (argc - i != 1) {
            usage();
            return 2;
        }
        return cmd_repo(argv[i], 0, argv + i + 1);
    }
    if ((strcmp(argv[i], "install") == 0 || strcmp(argv[i], "upgrade") == 0) &&
        (argc - i == 1 ? strcmp(argv[i], "upgrade") == 0 : !is_file_arg(argv[i + 1])))
        return cmd_repo(argv[i], argc - i - 1, argv + i + 1);
    if (strcmp(argv[i], "index") == 0) {
        unsigned long serial;

        if (argc - i != 8 || strcmp(argv[i + 1], "-k") != 0 || strcmp(argv[i + 3], "-s") != 0 ||
            strcmp(argv[i + 5], "-o") != 0 ||
            sp_parse_decimal(argv[i + 4], strlen(argv[i + 4]), 9223372036854775807UL,
                             &serial) != 0) {
            usage();
            return 2;
        }
        if (sp_index_build(argv[i + 2], serial, argv[i + 6], argv[i + 7], err) != 0)
            return fail(err);
        return 0;
    }
    if (strcmp(argv[i], "install") == 0 || strcmp(argv[i], "upgrade") == 0 ||
        strcmp(argv[i], "remove") == 0 || strcmp(argv[i], "recover") == 0)
        return cmd_change(argv[i], argc - i - 1, argv + i + 1);
    if (strcmp(argv[i], "list") == 0 || strcmp(argv[i], "files") == 0 ||
        strcmp(argv[i], "owner") == 0)
        return cmd_query(argv[i], argc - i - 1, argv + i + 1);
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
