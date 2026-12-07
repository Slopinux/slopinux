/*
 * Allocator debug-mode probes.
 *
 * Built against libsloplibc-debug.a. "normal" must succeed; "overflow", "double" and
 * "uaf" each trigger a guard check and must abort with a diagnostic and status 134.
 */

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int streq(const char *a, const char *b)
{
    size_t i = 0;

    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

int main(int argc, char **argv)
{
    char *p;
    char *q;

    if (argc < 2)
        return 2;

    if (streq(argv[1], "normal")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        memset(p, 0x5a, 32);
        free(p);
        (void)!write(1, "malloc-debug: PASS\n", 19);
        return 0;
    }

    if (streq(argv[1], "overflow")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        p[32] = 1; /* first suffix canary byte */
        free(p);
        return 0;
    }

    if (streq(argv[1], "slack")) {
        p = malloc(20);
        if (p == NULL)
            return 1;
        p[20] = 0; /* alignment slack must be guarded */
        free(p);
        return 0;
    }

    if (streq(argv[1], "slack15")) {
        p = malloc(17);
        if (p == NULL)
            return 1;
        memset(p, 'x', 32); /* 15 bytes past the requested size */
        free(p);
        return 0;
    }

    if (streq(argv[1], "realloc-freed")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        free(p);
        p = realloc(p, 32); /* must abort, not hand out the freed block */
        if (p != NULL)
            free(p);
        return 0;
    }

    if (streq(argv[1], "double")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        free(p);
        free(p);
        return 0;
    }

    /* The first and the last byte of a freed payload: the front canary's first byte
     * and the rear canary's last (payload 16 + 32 + 16 bytes for malloc(32)). */
    if (streq(argv[1], "uaf-first") || streq(argv[1], "uaf-last")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        free(p);
        if (streq(argv[1], "uaf-first"))
            p[-16] = 1;
        else
            p[47] = 1;
        q = malloc(32);
        if (q == NULL)
            return 1;
        free(q);
        return 0;
    }

    if (streq(argv[1], "uaf")) {
        p = malloc(32);
        if (p == NULL)
            return 1;
        free(p);
        p[0] = 1; /* write to freed memory */
        q = malloc(32);
        if (q == NULL)
            return 1;
        free(q);
        return 0;
    }

    return 2;
}
