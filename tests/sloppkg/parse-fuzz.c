/*
 * Generated-input test for the .slpkg reader (Stage 8 #3, criterion 2). Feeds every
 * manifest-NNNNN file to sp_manifest_parse and every package-NNNNN.slpkg to the full
 * reader (header, trusted key, signature, manifest, payload hashes), in a UBSan-trap
 * build. Each input must finish within 2 seconds; the runner limits the whole run.
 *
 * and every index-NNNNN to sp_index_parse (Stage 8 #5).
 *
 * Usage: sloppkg-parse-fuzz CORPUS-DIR MANIFESTS PACKAGES INDEXES [-v]
 * With -v every input path is printed before it is parsed, to find a crashing one.
 * The trusted keys are CORPUS-DIR/keys/ *.pub.
 */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sloppkg.h"

static double now(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static unsigned long parse_count(const char *text)
{
    unsigned long value;

    if (sp_parse_decimal(text, strlen(text), 1000000UL, &value) != 0)
        return 0;
    return value;
}

int main(int argc, char **argv)
{
    static char path[4096];
    struct sp_keyring ring;
    char err[SP_ERR_SIZE];
    unsigned long manifests, packages, indexes, i, accepted = 0, refused = 0;
    struct sp_buf data = {0};
    double worst = 0.0;

    int verbose = argc == 6 && strcmp(argv[5], "-v") == 0;

    if (argc != 5 && !verbose) {
        fputs("usage: sloppkg-parse-fuzz CORPUS-DIR MANIFESTS PACKAGES INDEXES [-v]\n", stderr);
        return 2;
    }
    manifests = parse_count(argv[2]);
    packages = parse_count(argv[3]);
    indexes = parse_count(argv[4]);
    (void)snprintf(path, sizeof path, "%s/keys", argv[1]);
    if (sp_keyring_load(path, &ring, err) != 0 || ring.count == 0) {
        fprintf(stderr, "sloppkg-parse-fuzz: keyring: %s\n", ring.count ? err : "no keys");
        return 1;
    }
    for (i = 0; i < manifests + packages + indexes; i++) {
        double start = now(), took;
        int ok;

        if (i < manifests) {
            struct sp_manifest m;

            (void)snprintf(path, sizeof path, "%s/manifest-%05lu", argv[1], i);
            if (sp_read_file(path, 4UL * 1024UL * 1024UL, &data, err) != 0) {
                fprintf(stderr, "sloppkg-parse-fuzz: %s\n", err);
                return 1;
            }
            if (verbose) {
                puts(path);
                fflush(stdout);
            }
            ok = sp_manifest_parse(data.data, data.len, &m, err) == 0;
            if (ok)
                sp_manifest_free(&m);
        } else if (i >= manifests + packages) {
            struct sp_index idx;

            (void)snprintf(path, sizeof path, "%s/index-%05lu", argv[1], i - manifests - packages);
            if (sp_read_file(path, 16UL * 1024UL * 1024UL, &data, err) != 0) {
                fprintf(stderr, "sloppkg-parse-fuzz: %s\n", err);
                return 1;
            }
            if (verbose) {
                puts(path);
                fflush(stdout);
            }
            ok = sp_index_parse(data.data, data.len, &idx, err) == 0;
            if (ok)
                sp_index_free(&idx);
        } else {
            struct sp_package pkg;

            (void)snprintf(path, sizeof path, "%s/package-%05lu.slpkg", argv[1],
                           i - manifests);
            if (verbose) {
                puts(path);
                fflush(stdout);
            }
            ok = sp_package_open(path, &ring, &pkg, err) == 0;
            if (ok) {
                ok = sp_package_check_payload(&pkg, err) == 0;
                sp_package_close(&pkg);
            }
        }
        if (ok)
            accepted++;
        else
            refused++;
        took = now() - start;
        if (took > worst)
            worst = took;
        if (took > 2.0) {
            fprintf(stderr, "sloppkg-parse-fuzz: FAIL: %s took more than 2 s\n", path);
            return 1;
        }
    }
    sp_buf_free(&data);
    fprintf(stderr, "sloppkg-parse-fuzz: parsed %lu inputs (%lu manifests, %lu packages, "
            "%lu indexes); %lu accepted, %lu refused; slowest %.3f s\n",
            manifests + packages + indexes, manifests, packages, indexes, accepted, refused,
            worst);
    return 0;
}
