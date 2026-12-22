/*
 * xxd: hex dump and reverse hex dump (narrow subset of the common tool).
 * Normal dumps use 16 bytes per line, groups of 2; -p prints plain hex and
 * -r reverses either format. -s skips input bytes, -l limits the dump length.
 */

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

#define XXD_MAX_COLUMNS 256
#define XXD_MAX_GAP (16ULL * 1024ULL * 1024ULL)

struct xxd_options {
    unsigned long long offset;
    unsigned long long limit;
    unsigned int columns;
    unsigned int group;
    int limit_set;
    int columns_set;
    int plain;
    int reverse;
    int upper;
};

static int hex_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static char hex_digit(unsigned int value, int upper)
{
    return (char)(value < 10 ? '0' + value :
                  (upper ? 'A' : 'a') + (value - 10));
}

static int parse_nonnegative(const char *text, unsigned long long *value)
{
    long long number;

    if (box_parse_number(text, &number) != 0 || number < 0)
        return -1;
    *value = (unsigned long long)number;
    return 0;
}

static int parse_bounded(const char *text, unsigned int low,
                         unsigned int high, unsigned int *value)
{
    unsigned int number;

    if (box_parse_uint(text, &number) != 0 ||
        number < low || number > high)
        return -1;
    *value = number;
    return 0;
}

static int is_printable(unsigned char c)
{
    return c >= 0x20 && c <= 0x7e;
}

static int write_zeroes(FILE *out, unsigned long long count)
{
    static const char zeros[4096];

    while (count > 0) {
        size_t chunk = count > sizeof zeros ? sizeof zeros : (size_t)count;

        if (fwrite(zeros, 1, chunk, out) != chunk)
            return -1;
        count -= chunk;
    }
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

static int dump_forward(FILE *in, FILE *out, const struct xxd_options *options)
{
    unsigned char data[XXD_MAX_COLUMNS];
    unsigned long long position = options->offset;
    unsigned long long remaining = options->limit;
    unsigned int columns = options->columns;

    if (skip_input(in, options->offset) != 0)
        return -1;
    for (;;) {
        size_t want = columns;
        size_t got;

        if (options->limit_set) {
            if (remaining == 0)
                break;
            if (want > remaining)
                want = (size_t)remaining;
        }
        got = fread(data, 1, want, in);
        if (got == 0)
            break;
        if (options->plain) {
            for (size_t i = 0; i < got; i++) {
                if (fputc(hex_digit(data[i] >> 4, options->upper), out) == EOF ||
                    fputc(hex_digit(data[i] & 0x0f, options->upper), out) == EOF)
                    return -2;
            }
            if (fputc('\n', out) == EOF)
                return -2;
        } else {
            if (fprintf(out, "%08llx: ", position) < 0)
                return -2;
            for (unsigned int i = 0; i < columns; i++) {
                if (i > 0 && i % options->group == 0 &&
                    fputc(' ', out) == EOF)
                    return -2;
                if (i < got) {
                    if (fputc(hex_digit(data[i] >> 4, options->upper), out) == EOF ||
                        fputc(hex_digit(data[i] & 0x0f, options->upper), out) == EOF)
                        return -2;
                } else if (fputs("  ", out) == EOF) {
                    return -2;
                }
            }
            if (fputs("  ", out) == EOF)
                return -2;
            for (size_t i = 0; i < got; i++) {
                if (fputc(is_printable(data[i]) ? data[i] : '.', out) == EOF)
                    return -2;
            }
            if (fputc('\n', out) == EOF)
                return -2;
        }
        if (options->limit_set)
            remaining -= got;
        position += got;
        if (got < want)
            break;
    }
    if (ferror(in))
        return -1;
    return 0;
}

static int reverse_plain(const char *data, size_t length, FILE *out)
{
    int high = -1;

    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)data[i];
        int value;

        if (isspace(c))
            continue;
        value = hex_value(c);
        if (value < 0) {
            box_error("invalid hex input");
            return -1;
        }
        if (high < 0) {
            high = value;
        } else {
            if (fputc((high << 4) | value, out) == EOF)
                return -2;
            high = -1;
        }
    }
    if (high >= 0) {
        box_error("odd number of hex digits");
        return -1;
    }
    return 0;
}

static int reverse_normal(const char *data, size_t length, FILE *out)
{
    unsigned long long current = 0;
    unsigned long long line_number = 0;
    size_t position = 0;

    while (position < length) {
        const char *line = data + position;
        const char *line_end = memchr(line, '\n', length - position);
        const char *colon;
        size_t line_length;
        unsigned long long offset = 0;
        const char *p;
        int non_space = 0;
        size_t hex_digits = 0;
        int overflow = 0;

        if (line_end == NULL)
            line_end = data + length;
        line_length = (size_t)(line_end - line);
        position = (size_t)(line_end - data);
        if (position < length)
            position++;
        line_number++;
        if (line_length > 0 && line[line_length - 1] == '\r')
            line_length--;
        for (size_t i = 0; i < line_length; i++) {
            if (!isspace((unsigned char)line[i])) {
                non_space = 1;
                break;
            }
        }
        if (!non_space)
            continue;
        colon = memchr(line, ':', line_length);
        if (colon == NULL || colon == line) {
            box_error("line %llu: malformed hex dump", line_number);
            return -1;
        }
        for (p = line; p < colon; p++) {
            int value;

            if (*p == ' ')
                break;
            value = hex_value((unsigned char)*p);
            if (value < 0 || hex_digits >= 16) {
                box_error("line %llu: malformed hex dump", line_number);
                return -1;
            }
            if (offset > (~0ULL >> 4))
                overflow = 1;
            offset = (offset << 4) | (unsigned long long)value;
            hex_digits++;
        }
        if (hex_digits == 0 || overflow ||
            (p < colon)) {
            box_error("line %llu: malformed hex dump", line_number);
            return -1;
        }
        if (offset < current) {
            box_error("line %llu: offset moves backwards", line_number);
            return -1;
        }
        if (offset - current > XXD_MAX_GAP) {
            box_error("line %llu: offset gap is too large", line_number);
            return -1;
        }
        p = colon + 1;
        if (p < line + line_length && *p == ' ')
            p++;
        while (p < line + line_length) {
            int high;
            int low;

            if (p + 1 < line + line_length && p[0] == ' ' && p[1] == ' ')
                break;
            if (*p == ' ') {
                p++;
                continue;
            }
            if (p + 1 >= line + line_length) {
                box_error("line %llu: malformed hex dump", line_number);
                return -1;
            }
            high = hex_value((unsigned char)p[0]);
            low = hex_value((unsigned char)p[1]);
            if (high < 0 || low < 0) {
                box_error("line %llu: malformed hex dump", line_number);
                return -1;
            }
            /* Only a complete first byte commits the gap. */
            if (current < offset) {
                if (write_zeroes(out, offset - current) != 0)
                    return -2;
                current = offset;
            }
            if (fputc((high << 4) | low, out) == EOF)
                return -2;
            current++;
            p += 2;
        }
        if (current <= offset) {
            box_error("line %llu: missing hex data", line_number);
            return -1;
        }
    }
    return 0;
}

int cmd_xxd(int argc, char **argv)
{
    struct xxd_options options = {
        0, 0, 0, 2, 0, 0, 0, 0, 0
    };
    int first = 1;
    const char *input_path = NULL;
    const char *output_path = NULL;
    FILE *in = stdin;
    FILE *out = stdout;
    int close_in = 0;
    int close_out = 0;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[1] != 'l' && argument[1] != 's' &&
            argument[1] != 'c' && argument[1] != 'g') {
            for (const char *p = argument + 1; *p != '\0'; p++) {
                if (*p == 'p')
                    options.plain = 1;
                else if (*p == 'r')
                    options.reverse = 1;
                else if (*p == 'u')
                    options.upper = 1;
                else
                    return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
            }
            first++;
            continue;
        }
        if (strcmp(argument, "-l") == 0) {
            if (first + 1 >= argc ||
                parse_nonnegative(argv[first + 1], &options.limit) != 0)
                return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
            options.limit_set = 1;
            first++;
        } else if (strcmp(argument, "-s") == 0) {
            if (first + 1 >= argc ||
                parse_nonnegative(argv[first + 1], &options.offset) != 0)
                return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
            first++;
        } else if (strcmp(argument, "-c") == 0) {
            if (first + 1 >= argc ||
                parse_bounded(argv[first + 1], 1, XXD_MAX_COLUMNS,
                              &options.columns) != 0)
                return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
            options.columns_set = 1;
            first++;
        } else if (strcmp(argument, "-g") == 0) {
            if (first + 1 >= argc ||
                parse_bounded(argv[first + 1], 1, XXD_MAX_COLUMNS,
                              &options.group) != 0)
                return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
            first++;
        } else {
            return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
        }
        first++;
    }
    if (argc - first > 2)
        return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
    if (first < argc)
        input_path = argv[first];
    if (first + 1 < argc)
        output_path = argv[first + 1];
    if (!options.columns_set)
        options.columns = options.plain ? 30 : 16;
    if (options.reverse && (options.limit_set || options.offset != 0))
        return box_usage("[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]");
    if (input_path != NULL && strcmp(input_path, "-") != 0) {
        in = fopen(input_path, "rb");
        if (in == NULL) {
            box_perror(input_path);
            return 1;
        }
        close_in = 1;
    }
    if (output_path != NULL && strcmp(output_path, "-") != 0) {
        struct stat source_stat;
        struct stat output_stat;

        /* Open once without truncation. Keep the checked descriptor for I/O. */
        if (fstat(fileno(in), &source_stat) != 0) {
            box_perror(input_path);
            if (close_in)
                (void)fclose(in);
            return 1;
        }
        out = fopen(output_path, "ab");
        if (out == NULL || fstat(fileno(out), &output_stat) != 0) {
            box_perror(output_path);
            result = 1;
        } else if (source_stat.st_dev == output_stat.st_dev &&
                   source_stat.st_ino == output_stat.st_ino) {
            box_error("%s and %s are the same file", input_path,
                      output_path);
            result = 1;
        } else if (S_ISREG(output_stat.st_mode) && ftruncate(fileno(out), 0) != 0) {
            box_perror(output_path);
            result = 1;
        }
        if (result) {
            if (out != NULL)
                (void)fclose(out);
            if (close_in)
                (void)fclose(in);
            return 1;
        }
        close_out = 1;
    }
    if (options.reverse) {
        char *data = NULL;
        size_t length = 0;

        if (box_read_all(in, &data, &length) != 0) {
            box_perror(input_path == NULL ? "standard input" : input_path);
            result = 1;
        } else {
            int status;

            if (options.plain)
                status = reverse_plain(data, length, out);
            else
                status = reverse_normal(data, length, out);
            if (status != 0)
                result = 1;
            free(data);
        }
    } else {
        int status = dump_forward(in, out, &options);

        if (status == -1) {
            box_perror(input_path == NULL ? "standard input" : input_path);
            result = 1;
        } else if (status != 0) {
            result = 1;
        }
    }
    if (close_in && fclose(in) != 0) {
        box_perror(input_path);
        result = 1;
    }
    if (close_out) {
        int failed = ferror(out);

        if (fclose(out) != 0)
            failed = 1;
        if (failed) {
            box_perror(output_path);
            result = 1;
        }
    } else if (ferror(out)) {
        box_write_error();
        result = 1;
    }
    return result;
}
