/*
 * sloparc: the Slopinux archiver (sub-item 14h, D-141, docs/slopcc/README.md §12).
 *
 *   sloparc rcs ARCHIVE OBJECT...
 *
 * Creates ARCHIVE from the objects, in command-line order, with a symbol index, in the
 * System V / GNU format that slopld and GNU ld read (arfile.h). "rcs" is the one
 * operation the project's build uses (`ar rcs`, after removing the archive): r inserts
 * the files, c creates the archive, s writes the index; the letters may come in any
 * order, with or without a leading "-". ARCHIVE must not exist: replacing members of an
 * existing archive is not supported. The output depends only on the objects' names
 * (the last path component) and bytes: dates, uid and gid are 0, every mode is 644.
 * Exit status: 0 success, 1 errors (diagnostics on standard error, no archive written),
 * 2 usage errors.
 */

#include <stdio.h>
#include <string.h>

#include "arfile.h"

#define USAGE "usage: sloparc rcs ARCHIVE OBJECT...\n"

static int usage(const char *why, const char *what)
{
    (void)fprintf(stderr, "sloparc: %s", why);
    if (what != NULL) {
        (void)fputs(": ", stderr);
        tool_put_escaped(stderr, what);
    }
    (void)putc('\n', stderr);
    (void)fputs(USAGE, stderr);
    return 2;
}

/* 1 if `key` is r, c and s once each, in any order, after an optional "-". */
static int good_key(const char *key)
{
    int r = 0, c = 0, s = 0;

    if (*key == '-')
        key++;
    if (*key == '\0')
        return 0;
    for (; *key != '\0'; key++) {
        if (*key == 'r')
            r++;
        else if (*key == 'c')
            c++;
        else if (*key == 's')
            s++;
        else
            return 0;
    }
    return r == 1 && c == 1 && s == 1;
}

int main(int argc, char **argv)
{
    static struct tool t;
    struct ar_input *in;
    struct buf out;
    size_t n, i;

    if (argc < 2)
        return usage("no operation given", NULL);
    if (!good_key(argv[1]))
        return usage("only the operation rcs is supported, not", argv[1]);
    if (argc < 3)
        return usage("no archive given", NULL);
    if (argv[2][0] == '-')
        return usage("unknown option", argv[2]);
    if (argc < 4)
        return usage("no input files", NULL);
    tool_init(&t, "sloparc", stderr, TOOL_ARENA_LIMIT);
    n = (size_t)argc - 3;
    in = tool_array(&t, n, sizeof *in);
    if (in == NULL)
        return 1;
    for (i = 0; i < n && !t.fatal; i++) {
        unsigned char *data;
        size_t size;

        in[i].path = argv[3 + i];
        if (in[i].path[0] == '-')
            return usage("unknown option", in[i].path);
        if (tool_read_file(&t, in[i].path, TOOL_MAX_FILE, &data, &size)) {
            in[i].data = data;
            in[i].size = size;
        }
    }
    if (t.errors != 0)
        return 1;
    buf_init(&out, &t);
    if (!ar_build(&t, in, n, &out))
        return 1;
    if (!tool_write_file(&t, argv[2], out.data, out.len, 0666u, 0))
        return 1;
    tool_release(&t);
    return 0;
}
