/*
 * grep: fixed-string line matching (Stage 4 #5). Regular expressions are outside the
 * documented scope; a pattern containing BRE metacharacters is rejected unless -F is
 * given, so a regex-looking pattern cannot silently search for its literal text.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

struct grep_options {
    const char *pattern;
    size_t pattern_length;
    int ignore_case;
    int invert;
    int line_number;
    int count;
    int list_files;
    int quiet;
    int fixed;
};

static unsigned char fold(unsigned char c, int ignore_case)
{
    if (ignore_case && c >= 'A' && c <= 'Z')
        return (unsigned char)(c + ('a' - 'A'));
    return c;
}

static int has_bre_metacharacter(const char *pattern)
{
    for (const char *p = pattern; *p != '\0'; p++) {
        if (*p == '^' || *p == '$' || *p == '.' || *p == '*' ||
            *p == '[' || *p == '\\')
            return 1;
    }
    return 0;
}

static int contains(const char *text, size_t text_length,
                    const struct grep_options *options)
{
    size_t pattern_length = options->pattern_length;

    if (pattern_length == 0)
        return 1;
    if (text_length < pattern_length)
        return 0;
    for (size_t i = 0; i + pattern_length <= text_length; i++) {
        size_t j = 0;

        while (j < pattern_length &&
               fold((unsigned char)text[i + j], options->ignore_case) ==
                   fold((unsigned char)options->pattern[j],
                        options->ignore_case))
            j++;
        if (j == pattern_length)
            return 1;
    }
    return 0;
}

static int write_prefix(const char *display, int show_name,
                        unsigned long line_number, int show_line_number)
{
    if (show_name && fputs(display, stdout) == EOF)
        return -1;
    if (show_name && fputc(':', stdout) == EOF)
        return -1;
    if (show_line_number && printf("%lu:", line_number) < 0)
        return -1;
    return 0;
}

/* Returns 1 when -q may stop the whole search. */
static int grep_stream(FILE *in, const char *label, const char *display,
                       int show_name, const struct grep_options *options,
                       int *found, int *error)
{
    char *data;
    size_t length;
    size_t position = 0;
    unsigned long line_number = 0;
    unsigned long matches = 0;

    if (box_read_all(in, &data, &length) != 0) {
        box_perror(label);
        *error = 1;
        return 0;
    }
    while (position < length) {
        size_t end = position;

        while (end < length && data[end] != '\n')
            end++;
        line_number++;
        if (contains(data + position, end - position, options) !=
            options->invert) {
            *found = 1;
            matches++;
            if (options->quiet) {
                free(data);
                return 1;
            }
            if (options->list_files) {
                if (puts(display) == EOF) {
                    box_error("write error");
                    *error = 1;
                }
                free(data);
                return 0;
            }
            if (!options->count &&
                (write_prefix(display, show_name, line_number,
                              options->line_number) != 0 ||
                 fwrite(data + position, 1, end - position, stdout) !=
                     end - position ||
                 fputc('\n', stdout) == EOF)) {
                box_error("write error");
                *error = 1;
                free(data);
                return 0;
            }
        }
        if (end == length)
            break;
        position = end + 1;
    }
    if (options->count) {
        if ((show_name && printf("%s:", display) < 0) ||
            printf("%lu\n", matches) < 0) {
            box_error("write error");
            *error = 1;
        }
    }
    free(data);
    return 0;
}

static int grep_file(const char *path, int show_name,
                     const struct grep_options *options, int *found, int *error)
{
    FILE *in;
    int stop;

    if (strcmp(path, "-") == 0) {
        return grep_stream(stdin, "(standard input)", "(standard input)",
                           show_name, options, found, error);
    }
    in = fopen(path, "rb");
    if (in == NULL) {
        box_perror(path);
        *error = 1;
        return 0;
    }
    stop = grep_stream(in, path, path, show_name, options, found, error);
    if (fclose(in) != 0) {
        box_perror(path);
        *error = 1;
    }
    return stop;
}

int cmd_grep(int argc, char **argv)
{
    struct grep_options options;
    int first = 1;
    int files;
    int found = 0;
    int error = 0;

    (void)memset(&options, 0, sizeof options);
    while (first < argc) {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[0] != '-' || argument[1] == '\0')
            break;
        for (const char *p = argument + 1; *p != '\0'; p++) {
            if (*p == 'c')
                options.count = 1;
            else if (*p == 'i')
                options.ignore_case = 1;
            else if (*p == 'l')
                options.list_files = 1;
            else if (*p == 'n')
                options.line_number = 1;
            else if (*p == 'q')
                options.quiet = 1;
            else if (*p == 'v')
                options.invert = 1;
            else if (*p == 'F')
                options.fixed = 1;
            else
                return box_usage("[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]");
        }
        first++;
    }
    if (first >= argc)
        return box_usage("[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]");
    options.pattern = argv[first++];
    options.pattern_length = strlen(options.pattern);
    if (!options.fixed && has_bre_metacharacter(options.pattern)) {
        box_error("regular expressions are not supported; use -F for a literal pattern");
        return 2;
    }
    files = argc - first;
    if (files == 0) {
        if (grep_file("-", 0, &options, &found, &error) != 0)
            return error ? 2 : 0;
    } else {
        int show_name = files > 1;

        for (int i = first; i < argc; i++) {
            if (grep_file(argv[i], show_name, &options, &found, &error) != 0)
                break;
        }
    }
    if (options.quiet && found)
        return 0;
    if (error)
        return 2;
    return found ? 0 : 1;
}
