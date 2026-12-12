/*
 * slopld: the Slopinux static linker (sub-item 14h, D-141, docs/slopcc/README.md §10).
 *
 *   slopld [-static] [--wrap=SYMBOL]... [-Map=FILE] -o OUTPUT INPUT...
 *
 * -o OUTPUT      the executable to write (required)
 * -Map=FILE      also write the link map (-Map FILE works too); the ELF audit reads it
 * --wrap=SYMBOL  undefined references to SYMBOL resolve to __wrap_SYMBOL, those to
 *                __real_SYMBOL to SYMBOL (--wrap SYMBOL works too)
 * -static        accepted: slopld only makes static executables
 *
 * INPUT is an ELF64 x86-64 relocatable object or an archive. The options are those of
 * the project's link commands as GCC passes them to the linker; any other option is a
 * usage error. Exit status: 0 success, 1 link errors (diagnostics on standard error,
 * no output or map written), 2 usage errors.
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ld.h"

#define USAGE "usage: slopld [-static] [--wrap=SYMBOL]... [-Map=FILE] -o OUTPUT INPUT...\n"

static int usage(const char *why, const char *what)
{
    if (what != NULL)
        (void)fprintf(stderr, "slopld: %s: %s\n", why, what);
    else
        (void)fprintf(stderr, "slopld: %s\n", why);
    (void)fputs(USAGE, stderr);
    return 2;
}

int main(int argc, char **argv)
{
    static struct tool t;
    struct ld_input_file *inputs;
    const char **wraps;
    const char *output = NULL, *map_path = NULL;
    struct ld_options opt;
    struct buf image, map;
    size_t ninputs = 0, nwrap = 0;
    int i;

    tool_init(&t, "slopld", stderr, TOOL_ARENA_LIMIT);
    inputs = tool_array(&t, (size_t)argc, sizeof *inputs);
    wraps = tool_array(&t, (size_t)argc, sizeof *wraps);
    if (inputs == NULL || wraps == NULL)
        return 1;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *value = NULL;

        if (strcmp(a, "-o") == 0 || strcmp(a, "-Map") == 0 || strcmp(a, "--wrap") == 0) {
            if (i + 1 >= argc)
                return usage("missing value after", a);
            value = argv[++i];
        } else if (strncmp(a, "-Map=", 5) == 0 || strncmp(a, "--wrap=", 7) == 0) {
            value = strchr(a, '=') + 1;
        }
        if (strcmp(a, "-o") == 0) {
            if (output != NULL)
                return usage("-o given twice", NULL);
            output = value;
        } else if (strncmp(a, "-Map", 4) == 0 && value != NULL) {
            if (map_path != NULL)
                return usage("-Map given twice", NULL);
            if (value[0] == '\0')
                return usage("empty file name for", "-Map");
            map_path = value;
        } else if (strncmp(a, "--wrap", 6) == 0 && value != NULL) {
            if (value[0] == '\0')
                return usage("empty symbol name for", "--wrap");
            wraps[nwrap++] = value;
        } else if (strcmp(a, "-static") == 0) {
            continue;
        } else if (a[0] == '-') {
            return usage("unknown option", a);
        } else {
            inputs[ninputs++].path = a;
        }
    }
    if (output == NULL || output[0] == '\0')
        return usage("no output file (-o) given", NULL);
    if (ninputs == 0)
        return usage("no input files", NULL);

    for (i = 0; (size_t)i < ninputs && !t.fatal; i++) {
        unsigned char *data;
        size_t size;

        if (tool_read_file(&t, inputs[i].path, TOOL_MAX_FILE, &data, &size)) {
            inputs[i].data = data;
            inputs[i].size = size;
        }
    }
    if (t.errors != 0)
        return 1;
    opt.inputs = inputs;
    opt.ninputs = ninputs;
    opt.wrap = wraps;
    opt.nwrap = nwrap;
    opt.want_map = map_path != NULL;
    buf_init(&image, &t);
    buf_init(&map, &t);
    if (!ld_link(&t, &opt, &image, &map))
        return 1;
    if (!tool_write_file(&t, output, image.data, image.len, 0777u, 1))
        return 1;
    if (map_path != NULL && !tool_write_file(&t, map_path, map.data, map.len, 0666u, 1)) {
        (void)unlink(output);
        return 1;
    }
    tool_release(&t);
    return 0;
}
