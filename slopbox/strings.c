/*
 * strings: print runs of printable characters from files or standard input.
 * Printable means ASCII 0x20..0x7e and tab (0x09), matching the common tool.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

struct strings_options {
    unsigned int minimum;
    char offset_format;
};

static int printable(unsigned char c)
{
    return (c >= 0x20 && c <= 0x7e) || c == '\t';
}

static int emit_prefix(char format, unsigned long long offset)
{
    switch (format) {
    case 'd':
        return printf("%7llu ", offset) < 0 ? -1 : 0;
    case 'o':
        return printf("%7llo ", offset) < 0 ? -1 : 0;
    default:
        return printf("%7llx ", offset) < 0 ? -1 : 0;
    }
}

static int emit_string(const struct strings_options *options,
                       unsigned long long offset, const char *text,
                       size_t length)
{
    if (options->offset_format != '\0' &&
        emit_prefix(options->offset_format, offset) != 0)
        return -1;
    if (fwrite(text, 1, length, stdout) != length)
        return -1;
    return fputc('\n', stdout) == EOF ? -1 : 0;
}

static int scan_stream(FILE *in, const char *label,
                       const struct strings_options *options, int *error)
{
    char *run = NULL;
    size_t length = 0;
    size_t capacity = 0;
    unsigned long long offset = 0;
    unsigned long long start = 0;
    unsigned char buffer[8192];

    for (;;) {
        size_t got = fread(buffer, 1, sizeof buffer, in);

        if (got == 0)
            break;
        for (size_t i = 0; i < got; i++) {
            unsigned char c = buffer[i];

            if (printable(c)) {
                if (length == 0)
                    start = offset;
                if (length + 1 > capacity) {
                    size_t next = capacity == 0 ? 64 : capacity * 2;
                    char *grown;

                    if (next < capacity || next < length + 1) {
                        box_error("out of memory");
                        *error = 1;
                        free(run);
                        return 0;
                    }
                    grown = realloc(run, next);
                    if (grown == NULL) {
                        box_error("out of memory");
                        *error = 1;
                        free(run);
                        return 0;
                    }
                    run = grown;
                    capacity = next;
                }
                run[length++] = (char)c;
            } else {
                if (length >= options->minimum &&
                    emit_string(options, start, run, length) != 0) {
                    box_write_error();
                    *error = 1;
                    free(run);
                    return 0;
                }
                length = 0;
            }
            offset++;
        }
    }
    if (ferror(in)) {
        box_perror(label);
        *error = 1;
        free(run);
        return 0;
    }
    if (length >= options->minimum &&
        emit_string(options, start, run, length) != 0) {
        box_write_error();
        *error = 1;
    }
    free(run);
    return 0;
}

int cmd_strings(int argc, char **argv)
{
    struct strings_options options = { 4, '\0' };
    int first = 1;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        if (strcmp(argv[first], "-n") == 0) {
            if (first + 1 >= argc ||
                box_parse_uint(argv[first + 1], &options.minimum) != 0 ||
                options.minimum == 0)
                return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
            first += 2;
        } else if (strncmp(argv[first], "-n", 2) == 0 &&
                   argv[first][2] != '\0') {
            if (box_parse_uint(argv[first] + 2, &options.minimum) != 0 ||
                options.minimum == 0)
                return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
            first++;
        } else if (strcmp(argv[first], "-t") == 0) {
            if (first + 1 >= argc || argv[first + 1][1] != '\0')
                return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
            options.offset_format = argv[first + 1][0];
            if (options.offset_format != 'd' &&
                options.offset_format != 'o' &&
                options.offset_format != 'x')
                return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
            first += 2;
        } else if (strncmp(argv[first], "-t", 2) == 0 &&
                   argv[first][2] != '\0' && argv[first][3] == '\0') {
            options.offset_format = argv[first][2];
            if (options.offset_format != 'd' &&
                options.offset_format != 'o' &&
                options.offset_format != 'x')
                return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
            first++;
        } else {
            return box_usage("[-n LENGTH] [-t FORMAT] [FILE...]");
        }
    }
    if (first == argc) {
        scan_stream(stdin, "standard input", &options, &result);
        return result;
    }
    for (int i = first; i < argc; i++) {
        FILE *in;
        int close_it;

        in = box_open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        scan_stream(in, argv[i], &options, &result);
        if (close_it && fclose(in) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}
