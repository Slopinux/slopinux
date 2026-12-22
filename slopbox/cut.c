/*
 * cut: select bytes (-b/-c) or delimiter-separated fields (-f) from each line.
 * Position lists accept N, N-M, N- and -M separated by commas or blanks.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define CUT_UNBOUNDED 0xffffffffU

struct cut_range {
    unsigned int start;
    unsigned int end;
};

struct cut_list {
    struct cut_range *items;
    size_t count;
    size_t capacity;
};

static int parse_index(const char **cursor, unsigned int *value)
{
    const char *p = *cursor;
    unsigned long long number = 0;
    int any = 0;

    while (*p >= '0' && *p <= '9') {
        unsigned int digit = (unsigned int)(*p - '0');

        if (number > (0xffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10ULL + digit;
        any = 1;
        p++;
    }
    if (!any || number == 0)
        return -1;
    *value = (unsigned int)number;
    *cursor = p;
    return 0;
}

static int append_range(struct cut_list *list, unsigned int start,
                        unsigned int end)
{
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? 8 : list->capacity * 2;
        struct cut_range *grown;

        if (capacity < list->capacity ||
            capacity > (size_t)-1 / sizeof *list->items)
            return -1;
        grown = realloc(list->items, capacity * sizeof *list->items);
        if (grown == NULL)
            return -1;
        list->items = grown;
        list->capacity = capacity;
    }
    list->items[list->count].start = start;
    list->items[list->count].end = end;
    list->count++;
    return 0;
}

static int parse_list(const char *text, struct cut_list *list)
{
    const char *p = text;

    if (*p == '\0')
        return -1;
    for (;;) {
        unsigned int start = 1;
        unsigned int end;
        int has_start = 0;

        if (*p == '-') {
            p++;
            if (parse_index(&p, &end) != 0 || end < start)
                return -1;
        } else {
            if (parse_index(&p, &start) != 0)
                return -1;
            has_start = 1;
            if (*p == '-') {
                p++;
                if (*p >= '0' && *p <= '9') {
                    if (parse_index(&p, &end) != 0)
                        return -1;
                } else {
                    end = CUT_UNBOUNDED;
                }
            } else {
                end = start;
            }
            if (has_start && end < start)
                return -1;
        }
        if (append_range(list, start, end) != 0)
            return -1;
        if (*p == '\0')
            break;
        if (*p == ',') {
            p++;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '\0' || *p == ',')
                return -1;
        } else if (*p == ' ' || *p == '\t') {
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == ',') {
                p++;
                while (*p == ' ' || *p == '\t')
                    p++;
                if (*p == '\0' || *p == ',')
                    return -1;
            } else if (*p == '\0') {
                return -1;
            }
        } else {
            return -1;
        }
    }
    return 0;
}

static int selected(const struct cut_list *list, unsigned long long position)
{
    for (size_t i = 0; i < list->count; i++) {
        const struct cut_range *range = &list->items[i];

        if (position >= range->start &&
            (range->end == CUT_UNBOUNDED || position <= range->end))
            return 1;
    }
    return 0;
}

static int emit_bytes(FILE *out, const char *line, size_t length,
                      const struct cut_list *list)
{
    for (size_t i = 0; i < length; i++) {
        if (selected(list, (unsigned long long)i + 1) &&
            fputc((unsigned char)line[i], out) == EOF)
            return -1;
    }
    return 0;
}

static int emit_fields(FILE *out, const char *line, size_t length,
                       int delimiter, int suppress,
                       const struct cut_list *list)
{
    size_t start = 0;
    unsigned long long field = 1;
    int printed = 0;

    if (memchr(line, delimiter, length) == NULL) {
        if (suppress)
            return 0;
        return fwrite(line, 1, length, out) == length ? 0 : -1;
    }
    for (size_t i = 0; i <= length; i++) {
        if (i == length || (unsigned char)line[i] == (unsigned char)delimiter) {
            if (selected(list, field)) {
                if (printed && fputc(delimiter, out) == EOF)
                    return -1;
                if (i > start &&
                    fwrite(line + start, 1, i - start, out) != i - start)
                    return -1;
                printed = 1;
            }
            start = i + 1;
            field++;
        }
    }
    return 0;
}

static int process_line(FILE *out, const char *line, size_t length,
                        int has_newline, int fields, int delimiter,
                        int suppress, const struct cut_list *list)
{
    int status;

    if (fields) {
        int has_delimiter = memchr(line, delimiter, length) != NULL;

        if (!has_delimiter && suppress)
            return 0;
        status = emit_fields(out, line, length, delimiter, suppress, list);
    } else {
        status = emit_bytes(out, line, length, list);
    }
    if (status != 0)
        return -1;
    if (has_newline && fputc('\n', out) == EOF)
        return -1;
    return 0;
}

int cmd_cut(int argc, char **argv)
{
    const char *list_text = NULL;
    int fields = 0;
    int bytes = 0;
    int delimiter = '\t';
    int delimiter_given = 0;
    int suppress = 0;
    int first = 1;
    int result = 0;
    int write_failed = 0;
    struct cut_list list = { NULL, 0, 0 };

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[1] == 'b' || argument[1] == 'c' ||
            argument[1] == 'f') {
            int is_fields = argument[1] == 'f';
            const char *value;

            if (is_fields ? bytes : fields)
                return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
            if (argument[2] != '\0') {
                value = argument + 2;
            } else {
                if (first + 1 >= argc)
                    return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
                value = argv[first + 1];
                first++;
            }
            if (is_fields)
                fields = 1;
            else
                bytes = 1;
            list_text = value;
        } else if (argument[1] == 'd') {
            if (argument[2] != '\0') {
                if (argument[3] != '\0')
                    return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
                delimiter = (unsigned char)argument[2];
            } else {
                if (first + 1 >= argc || strlen(argv[first + 1]) != 1)
                    return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
                delimiter = (unsigned char)argv[first + 1][0];
                first++;
            }
            delimiter_given = 1;
        } else if (strcmp(argument, "-s") == 0) {
            suppress = 1;
        } else {
            return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
        }
        first++;
    }
    if (list_text == NULL || (!fields && !bytes) ||
        (bytes && delimiter_given) || (bytes && suppress))
        return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
    if (parse_list(list_text, &list) != 0) {
        free(list.items);
        return box_usage("[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]");
    }
    if (first == argc) {
        static char *dash[] = { (char *)"cut", (char *)"-" };

        argv = dash;
        argc = 2;
        first = 1;
    }
    for (int i = first; i < argc && !write_failed; i++) {
        FILE *in;
        int close_it;
        char *data;
        size_t length;
        size_t position = 0;

        in = box_open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        if (box_read_all(in, &data, &length) != 0) {
            box_perror(argv[i]);
            if (close_it)
                (void)fclose(in);
            result = 1;
            continue;
        }
        if (close_it && fclose(in) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
        while (position < length) {
            size_t end = position;

            while (end < length && data[end] != '\n')
                end++;
            if (process_line(stdout, data + position, end - position,
                             end < length, fields, delimiter, suppress,
                             &list) != 0) {
                box_write_error();
                result = 1;
                write_failed = 1;
                break;
            }
            if (end == length)
                break;
            position = end + 1;
        }
        free(data);
    }
    free(list.items);
    return result;
}
