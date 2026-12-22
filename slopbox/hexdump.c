/*
 * hexdump: bounded hex/octal byte display. Supports -C (canonical with ASCII),
 * -x (two-byte hex words), -b (octal bytes), the default two-byte hex form,
 * -n/-s for length and offset, and -v to disable duplicate-row squeezing.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

enum hexdump_format {
    FORMAT_DEFAULT,
    FORMAT_CANONICAL,
    FORMAT_OCTAL,
    FORMAT_WORDS
};

struct hexdump_options {
    enum hexdump_format format;
    unsigned long long offset;
    unsigned long long length;
    int length_set;
    int verbose;
};

static int parse_nonnegative(const char *text, unsigned long long *value)
{
    long long number;

    if (box_parse_number(text, &number) != 0 || number < 0)
        return -1;
    *value = (unsigned long long)number;
    return 0;
}

static int skip_input(FILE *in, unsigned long long count)
{
    char buffer[4096];

    while (count > 0) {
        size_t want = count > sizeof buffer ? sizeof buffer : (size_t)count;
        size_t got = fread(buffer, 1, want, in);

        if (got == 0)
            return ferror(in) ? -1 : 0;
        count -= got;
    }
    return 0;
}

static void print_row(const struct hexdump_options *options,
                      unsigned long long position, const unsigned char *data,
                      size_t length)
{
    switch (options->format) {
    case FORMAT_CANONICAL:
        (void)printf("%08llx  ", position);
        for (size_t i = 0; i < 16; i++) {
            if (i == 8)
                (void)fputc(' ', stdout);
            if (i < length)
                (void)printf("%02x", data[i]);
            else
                (void)fputs("  ", stdout);
            (void)fputc(' ', stdout);
        }
        (void)fputc(' ', stdout);
        (void)fputc('|', stdout);
        for (size_t i = 0; i < length; i++) {
            unsigned char c = data[i];

            (void)fputc(c >= 0x20 && c <= 0x7e ? c : '.', stdout);
        }
        (void)fputs("|\n", stdout);
        break;
    case FORMAT_OCTAL:
        (void)printf("%07llx", position);
        for (size_t i = 0; i < 16; i++) {
            (void)fputc(' ', stdout);
            if (i < length)
                (void)printf("%03o", data[i]);
            else
                (void)fputs("   ", stdout);
        }
        (void)fputc('\n', stdout);
        break;
    case FORMAT_WORDS:
        (void)printf("%07llx", position);
        for (size_t word = 0; word < 8; word++) {
            size_t i = word * 2;

            if (i < length) {
                unsigned int value = data[i];

                if (i + 1 < length)
                    value |= (unsigned int)data[i + 1] << 8;
                (void)printf("    %04x", value);
            } else {
                (void)fputs("        ", stdout);
            }
        }
        (void)fputc('\n', stdout);
        break;
    default:
        (void)printf("%07llx", position);
        for (size_t word = 0; word < 8; word++) {
            size_t i = word * 2;

            if (i < length) {
                unsigned int value = data[i];

                if (i + 1 < length)
                    value |= (unsigned int)data[i + 1] << 8;
                (void)printf(" %04x", value);
            } else {
                (void)fputs("     ", stdout);
            }
        }
        (void)fputc('\n', stdout);
        break;
    }
}

static int dump(FILE *in, const struct hexdump_options *options)
{
    unsigned char data[16];
    unsigned char previous[16];
    unsigned long long position = options->offset;
    unsigned long long remaining = options->length;
    unsigned long long dumped = 0;
    int have_previous = 0;
    int squeezed = 0;
    int result = 0;

    if (skip_input(in, options->offset) != 0)
        return -1;
    for (;;) {
        size_t want = sizeof data;
        size_t got;

        if (options->length_set) {
            if (remaining == 0)
                break;
            if (want > remaining)
                want = (size_t)remaining;
        }
        got = fread(data, 1, want, in);
        if (got == 0)
            break;
        if (!options->verbose && got == sizeof data && have_previous &&
            memcmp(previous, data, sizeof data) == 0) {
            if (!squeezed) {
                (void)fputs("*\n", stdout);
                squeezed = 1;
            }
        } else {
            print_row(options, position, data, got);
            if (got == sizeof data) {
                memcpy(previous, data, sizeof data);
                have_previous = 1;
                squeezed = 0;
            } else {
                have_previous = 0;
                squeezed = 0;
            }
        }
        dumped += got;
        position += got;
        if (options->length_set)
            remaining -= got;
        if (got < want)
            break;
    }
    if (ferror(in))
        return -1;
    if (dumped > 0) {
        if (options->format == FORMAT_CANONICAL)
            (void)printf("%08llx\n", position);
        else
            (void)printf("%07llx\n", position);
    }
    if (ferror(stdout)) {
        box_write_error();
        result = 1;
    }
    return result;
}

int cmd_hexdump(int argc, char **argv)
{
    struct hexdump_options options = { FORMAT_DEFAULT, 0, 0, 0, 0 };
    int format_selected = 0;
    int first = 1;
    const char *path = NULL;
    FILE *in = stdin;
    int close_it = 0;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (strcmp(argument, "-C") == 0 ||
            strcmp(argument, "-b") == 0 ||
            strcmp(argument, "-x") == 0) {
            enum hexdump_format format = strcmp(argument, "-C") == 0 ?
                                         FORMAT_CANONICAL :
                                         (strcmp(argument, "-b") == 0 ?
                                          FORMAT_OCTAL : FORMAT_WORDS);

            if (format_selected && options.format != format)
                return box_usage("[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]");
            options.format = format;
            format_selected = 1;
        } else if (strcmp(argument, "-v") == 0) {
            options.verbose = 1;
        } else if (strcmp(argument, "-n") == 0) {
            if (first + 1 >= argc ||
                parse_nonnegative(argv[first + 1], &options.length) != 0)
                return box_usage("[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]");
            options.length_set = 1;
            first++;
        } else if (strcmp(argument, "-s") == 0) {
            if (first + 1 >= argc ||
                parse_nonnegative(argv[first + 1], &options.offset) != 0)
                return box_usage("[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]");
            first++;
        } else {
            return box_usage("[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]");
        }
        first++;
    }
    if (argc - first > 1)
        return box_usage("[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]");
    if (first < argc)
        path = argv[first];
    if (path != NULL && strcmp(path, "-") != 0) {
        in = fopen(path, "rb");
        if (in == NULL) {
            box_perror(path);
            return 1;
        }
        close_it = 1;
    }
    result = dump(in, &options);
    if (result < 0) {
        box_perror(path == NULL ? "standard input" : path);
        result = 1;
    }
    if (close_it && fclose(in) != 0) {
        box_perror(path);
        result = 1;
    }
    return result;
}
