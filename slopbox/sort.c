/*
 * sort: stable line sorting with byte order, numeric keys, reverse and unique
 * (Stage 4 #5).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

struct line {
    char *text;
    size_t length;
};

struct line_array {
    struct line *items;
    size_t count;
    size_t capacity;
};

struct sort_options {
    int numeric;
    int reverse;
    int unique;
};

static void free_lines(struct line_array *lines)
{
    for (size_t i = 0; i < lines->count; i++)
        free(lines->items[i].text);
    free(lines->items);
    lines->items = NULL;
    lines->count = 0;
    lines->capacity = 0;
}

static int append_line(struct line_array *lines, const char *text, size_t length)
{
    char *copy;

    if (lines->count == lines->capacity) {
        size_t capacity = lines->capacity == 0 ? 32 : lines->capacity * 2;
        struct line *grown;

        if (capacity < lines->capacity ||
            capacity > (size_t)-1 / sizeof *lines->items)
            return -1;
        grown = realloc(lines->items, capacity * sizeof *lines->items);
        if (grown == NULL)
            return -1;
        lines->items = grown;
        lines->capacity = capacity;
    }
    copy = malloc(length + 1);
    if (copy == NULL)
        return -1;
    memcpy(copy, text, length);
    copy[length] = '\0';
    lines->items[lines->count].text = copy;
    lines->items[lines->count].length = length;
    lines->count++;
    return 0;
}

static int read_lines(FILE *in, struct line_array *lines)
{
    char *data;
    size_t length;
    size_t position = 0;

    if (box_read_all(in, &data, &length) != 0)
        return -1;
    while (position < length) {
        size_t end = position;

        while (end < length && data[end] != '\n')
            end++;
        if (append_line(lines, data + position, end - position) != 0) {
            free(data);
            return -1;
        }
        if (end == length)
            break;
        position = end + 1;
    }
    free(data);
    return 0;
}

struct number {
    const char *integer;
    size_t integer_length;
    const char *fraction;
    size_t fraction_length;
    int negative;
    int zero;
};

static void parse_number(const struct line *line, struct number *number)
{
    const char *text = line->text;
    size_t length = line->length;
    size_t position = 0;
    size_t start;

    while (position < length &&
           (text[position] == ' ' || text[position] == '\t'))
        position++;
    if (position < length && (text[position] == '+' || text[position] == '-')) {
        number->negative = text[position] == '-';
        position++;
    } else {
        number->negative = 0;
    }
    start = position;
    while (position < length && text[position] >= '0' && text[position] <= '9')
        position++;
    while (start < position && text[start] == '0')
        start++;
    number->integer = text + start;
    number->integer_length = position - start;
    number->fraction = text + position;
    number->fraction_length = 0;
    if (position < length && text[position] == '.') {
        position++;
        number->fraction = text + position;
        while (position < length && text[position] >= '0' &&
               text[position] <= '9')
            position++;
        number->fraction_length = position - (size_t)(number->fraction - text);
    }
    number->zero = number->integer_length == 0;
    for (size_t i = 0; i < number->fraction_length; i++) {
        if (number->fraction[i] != '0') {
            number->zero = 0;
            break;
        }
    }
    if (number->zero)
        number->negative = 0;
}

static int compare_magnitude(const struct number *a, const struct number *b)
{
    size_t length;
    int result;

    if (a->integer_length != b->integer_length)
        return a->integer_length < b->integer_length ? -1 : 1;
    result = memcmp(a->integer, b->integer, a->integer_length);
    if (result != 0)
        return result < 0 ? -1 : 1;
    length = a->fraction_length > b->fraction_length ? a->fraction_length :
                                                       b->fraction_length;
    for (size_t i = 0; i < length; i++) {
        char left = i < a->fraction_length ? a->fraction[i] : '0';
        char right = i < b->fraction_length ? b->fraction[i] : '0';

        if (left != right)
            return left < right ? -1 : 1;
    }
    return 0;
}

static int compare_numeric(const struct line *left, const struct line *right)
{
    struct number a;
    struct number b;
    int result;

    parse_number(left, &a);
    parse_number(right, &b);
    if (a.negative != b.negative)
        return a.negative ? -1 : 1;
    result = compare_magnitude(&a, &b);
    return a.negative ? -result : result;
}

static int compare_lines(const struct line *left, const struct line *right,
                         const struct sort_options *options)
{
    size_t length;
    int result;

    if (options->numeric)
        return compare_numeric(left, right);
    length = left->length < right->length ? left->length : right->length;
    result = memcmp(left->text, right->text, length);
    if (result != 0)
        return result < 0 ? -1 : 1;
    if (left->length == right->length)
        return 0;
    return left->length < right->length ? -1 : 1;
}

/* GCC's analyzer cannot follow pointers stored in a reallocated array. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
static void merge(struct line *items, struct line *scratch, size_t left,
                  size_t middle, size_t right,
                  const struct sort_options *options)
{
    size_t i = left;
    size_t j = middle;
    size_t out = left;

    while (i < middle && j < right) {
        if (compare_lines(&items[j], &items[i], options) < 0)
            scratch[out++] = items[j++];
        else
            scratch[out++] = items[i++];
    }
    while (i < middle)
        scratch[out++] = items[i++];
    while (j < right)
        scratch[out++] = items[j++];
    memcpy(items + left, scratch + left, (right - left) * sizeof *items);
}
#pragma GCC diagnostic pop

static void merge_sort(struct line *items, struct line *scratch, size_t left,
                       size_t right, const struct sort_options *options)
{
    size_t middle;

    if (right - left < 2)
        return;
    middle = left + (right - left) / 2;
    merge_sort(items, scratch, left, middle, options);
    merge_sort(items, scratch, middle, right, options);
    merge(items, scratch, left, middle, right, options);
}

static void remove_duplicates(struct line_array *lines,
                              const struct sort_options *options)
{
    size_t out = 0;

    for (size_t i = 0; i < lines->count; i++) {
        if (out != 0 &&
            compare_lines(&lines->items[out - 1], &lines->items[i],
                          options) == 0) {
            free(lines->items[i].text);
        } else {
            if (out != i)
                lines->items[out] = lines->items[i];
            out++;
        }
    }
    lines->count = out;
}

int cmd_sort(int argc, char **argv)
{
    struct sort_options options;
    struct line_array lines;
    int first = 1;
    int result = 0;

    (void)memset(&options, 0, sizeof options);
    (void)memset(&lines, 0, sizeof lines);
    while (first < argc) {
        const char *argument = argv[first];

        if (strcmp(argument, "--") == 0) {
            first++;
            break;
        }
        if (argument[0] != '-' || argument[1] == '\0')
            break;
        for (const char *p = argument + 1; *p != '\0'; p++) {
            if (*p == 'n')
                options.numeric = 1;
            else if (*p == 'r')
                options.reverse = 1;
            else if (*p == 'u')
                options.unique = 1;
            else
                return box_usage("[-n] [-r] [-u] [FILE...]");
        }
        first++;
    }
    if (first == argc) {
        if (read_lines(stdin, &lines) != 0) {
            box_perror("(standard input)");
            free_lines(&lines);
            return 1;
        }
    } else {
        for (int i = first; i < argc; i++) {
            FILE *in;

            if (strcmp(argv[i], "-") == 0) {
                in = stdin;
            } else {
                in = fopen(argv[i], "rb");
                if (in == NULL) {
                    box_perror(argv[i]);
                    free_lines(&lines);
                    return 1;
                }
            }
            if (read_lines(in, &lines) != 0) {
                box_perror(argv[i]);
                free_lines(&lines);
                if (in != stdin)
                    (void)fclose(in);
                return 1;
            }
            if (in != stdin && fclose(in) != 0) {
                box_perror(argv[i]);
                free_lines(&lines);
                return 1;
            }
        }
    }
    if (lines.count > 1) {
        struct line *scratch;

        if (lines.count > (size_t)-1 / sizeof *scratch) {
            box_error("out of memory");
            free_lines(&lines);
            return 1;
        }
        scratch = malloc(lines.count * sizeof *scratch);
        if (scratch == NULL) {
            box_error("out of memory");
            free_lines(&lines);
            return 1;
        }
        merge_sort(lines.items, scratch, 0, lines.count, &options);
        free(scratch);
    }
    if (options.unique)
        remove_duplicates(&lines, &options);
    if (options.reverse) {
        for (size_t i = 0; i < lines.count / 2; i++) {
            struct line swap = lines.items[i];

            lines.items[i] = lines.items[lines.count - 1 - i];
            lines.items[lines.count - 1 - i] = swap;
        }
    }
    for (size_t i = 0; i < lines.count; i++) {
        if (fwrite(lines.items[i].text, 1, lines.items[i].length, stdout) !=
                lines.items[i].length ||
            fputc('\n', stdout) == EOF) {
            box_error("write error");
            result = 1;
            break;
        }
    }
    free_lines(&lines);
    return result;
}
