/*
 * Text commands for slopbox (Stage 4, D-021).
 */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

static int emit_escape(FILE *out, const char **cursor, int *stop)
{
    char c = *(*cursor)++;
    int value;
    int digits;

    switch (c) {
    case 'a': return fputc('\a', out) == EOF ? -1 : 0;
    case 'b': return fputc('\b', out) == EOF ? -1 : 0;
    case 'f': return fputc('\f', out) == EOF ? -1 : 0;
    case 'n': return fputc('\n', out) == EOF ? -1 : 0;
    case 'r': return fputc('\r', out) == EOF ? -1 : 0;
    case 't': return fputc('\t', out) == EOF ? -1 : 0;
    case 'v': return fputc('\v', out) == EOF ? -1 : 0;
    case '\\': return fputc('\\', out) == EOF ? -1 : 0;
    case 'c':
        *stop = 1;
        return 0;
    case '0':
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7':
        value = c - '0';
        digits = 1;
        while (digits < 3 && **cursor >= '0' && **cursor <= '7') {
            value = value * 8 + (**cursor - '0');
            (*cursor)++;
            digits++;
        }
        return fputc(value, out) == EOF ? -1 : 0;
    case 'x':
        value = 0;
        digits = 0;
        while (digits < 2 && isxdigit((unsigned char)**cursor)) {
            char h = **cursor;

            value = value * 16 + (h >= '0' && h <= '9' ? h - '0' :
                                  (h >= 'a' && h <= 'f' ? h - 'a' + 10 :
                                   h - 'A' + 10));
            (*cursor)++;
            digits++;
        }
        if (digits == 0)
            return fputc('x', out) == EOF ? -1 : 0;
        return fputc(value, out) == EOF ? -1 : 0;
    default:
        if (fputc('\\', out) == EOF)
            return -1;
        return fputc(c, out) == EOF ? -1 : 0;
    }
}

static int echo_string(FILE *out, const char *text, int escapes, int *stop)
{
    const char *p = text;

    while (*p != '\0' && !*stop) {
        if (escapes && *p == '\\') {
            p++;
            if (*p == '\0') {
                if (fputc('\\', out) == EOF)
                    return -1;
                break;
            }
            if (emit_escape(out, &p, stop) != 0)
                return -1;
        } else {
            if (fputc(*p++, out) == EOF)
                return -1;
        }
    }
    return 0;
}

int cmd_echo(int argc, char **argv)
{
    int newline = 1;
    int escapes = 0;
    int stop = 0;
    int first = 1;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "-n") == 0)
            newline = 0;
        else if (strcmp(argv[first], "-e") == 0)
            escapes = 1;
        else if (strcmp(argv[first], "-E") == 0)
            escapes = 0;
        else if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        } else {
            break;
        }
        first++;
    }
    for (int i = first; i < argc && !stop; i++) {
        if (i != first && fputc(' ', stdout) == EOF)
            return 1;
        if (echo_string(stdout, argv[i], escapes, &stop) != 0)
            return 1;
    }
    if (newline && !stop && fputc('\n', stdout) == EOF)
        return 1;
    return 0;
}

static FILE *open_input(const char *path, int *close_it)
{
    if (strcmp(path, "-") == 0) {
        *close_it = 0;
        return stdin;
    }
    *close_it = 1;
    return fopen(path, "rb");
}

int cmd_cat(int argc, char **argv)
{
    char buffer[8192];
    int result = 0;
    int first = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        first = 2;
    if (first == argc) {
        static char *dash[] = { (char *)"cat", (char *)"-" };

        return cmd_cat(2, dash);
    }
    for (int i = first; i < argc; i++) {
        int fd;
        int close_it;

        if (strcmp(argv[i], "-") == 0) {
            fd = 0;
            close_it = 0;
        } else {
            fd = open(argv[i], O_RDONLY | O_CLOEXEC);
            close_it = 1;
        }
        if (fd < 0) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        for (;;) {
            ssize_t got = read(fd, buffer, sizeof buffer);
            size_t done = 0;
            int write_failed = 0;

            if (got == 0)
                break;
            if (got < 0) {
                if (errno == EINTR)
                    continue;
                box_perror(argv[i]);
                result = 1;
                break;
            }
            while (done < (size_t)got) {
                ssize_t written = write(1, buffer + done, (size_t)got - done);

                if (written < 0) {
                    if (errno == EINTR)
                        continue;
                    write_failed = 1;
                    break;
                }
                if (written == 0) {
                    write_failed = 1;
                    break;
                }
                done += (size_t)written;
            }
            if (write_failed) {
                box_write_error();
                result = 1;
                break;
            }
        }
        if (close_it && close(fd) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

int cmd_head(int argc, char **argv)
{
    unsigned int lines = 10;
    int first = 1;
    int result = 0;

    if (argc > 1 && strcmp(argv[1], "-n") == 0) {
        if (argc < 3 || box_parse_uint(argv[2], &lines) != 0)
            return box_usage("[-n COUNT] [FILE...]");
        first = 3;
        if (first < argc && strcmp(argv[first], "--") == 0)
            first++;
    } else if (argc > 1 && strcmp(argv[1], "--") == 0) {
        first = 2;
    } else if (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0') {
        return box_usage("[-n COUNT] [FILE...]");
    }
    if (first == argc) {
        static char *dash[] = { (char *)"head", (char *)"-" };

        argv = dash;
        argc = 2;
        first = 1;
    }
    for (int i = first; i < argc; i++) {
        FILE *in;
        int close_it;
        unsigned int seen = 0;
        int c;

        in = open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        while (seen < lines && (c = fgetc(in)) != EOF) {
            if (fputc(c, stdout) == EOF) {
                box_write_error();
                result = 1;
                break;
            }
            if (c == '\n')
                seen++;
        }
        if (ferror(in)) {
            box_perror(argv[i]);
            result = 1;
        }
        if (close_it)
            (void)fclose(in);
    }
    return result;
}

int cmd_tail(int argc, char **argv)
{
    unsigned int lines = 10;
    int first = 1;
    int result = 0;

    if (argc > 1 && strcmp(argv[1], "-n") == 0) {
        if (argc < 3 || box_parse_uint(argv[2], &lines) != 0)
            return box_usage("[-n COUNT] [FILE...]");
        first = 3;
        if (first < argc && strcmp(argv[first], "--") == 0)
            first++;
    } else if (argc > 1 && strcmp(argv[1], "--") == 0) {
        first = 2;
    } else if (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0') {
        return box_usage("[-n COUNT] [FILE...]");
    }
    if (first == argc) {
        static char *dash[] = { (char *)"tail", (char *)"-" };

        argv = dash;
        argc = 2;
        first = 1;
    }
    for (int i = first; i < argc; i++) {
        FILE *in;
        int close_it;
        char *data;
        size_t length;
        size_t start;

        in = open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        if (box_read_all(in, &data, &length) != 0) {
            box_perror(argv[i]);
            result = 1;
            if (close_it)
                (void)fclose(in);
            continue;
        }
        if (close_it)
            (void)fclose(in);
        start = 0;
        if (lines == 0) {
            start = length;
        } else {
            unsigned int seen =
                length > 0 && data[length - 1] != '\n' ? 1U : 0U;
            size_t pos = length;

            while (pos > 0) {
                pos--;
                if (data[pos] == '\n') {
                    if (seen == lines) {
                        start = pos + 1;
                        break;
                    }
                    seen++;
                }
            }
        }
        if (length > start &&
            fwrite(data + start, 1, length - start, stdout) != length - start) {
            box_write_error();
            result = 1;
        }
        free(data);
    }
    return result;
}

int cmd_wc(int argc, char **argv)
{
    int do_lines = 0;
    int do_words = 0;
    int do_bytes = 0;
    int first = 1;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        for (const char *p = argv[first] + 1; *p != '\0'; p++) {
            if (*p == 'l')
                do_lines = 1;
            else if (*p == 'w')
                do_words = 1;
            else if (*p == 'c')
                do_bytes = 1;
            else
                return box_usage("[-c] [-l] [-w] [FILE...]");
        }
        first++;
    }
    if (!do_lines && !do_words && !do_bytes)
        do_lines = do_words = do_bytes = 1;
    if (first == argc) {
        static char *dash[] = { (char *)"wc", (char *)"-" };

        argv = dash;
        argc = 2;
        first = 1;
    }
    for (int i = first; i < argc; i++) {
        FILE *in;
        int close_it;
        char buffer[8192];
        size_t got;
        unsigned long long bytes = 0, lines = 0, words = 0;
        int in_word = 0;

        in = open_input(argv[i], &close_it);
        if (in == NULL) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        while ((got = fread(buffer, 1, sizeof buffer, in)) > 0) {
            bytes += got;
            for (size_t j = 0; j < got; j++) {
                unsigned char c = (unsigned char)buffer[j];

                if (c == '\n')
                    lines++;
                if (isspace(c)) {
                    in_word = 0;
                } else if (!in_word) {
                    words++;
                    in_word = 1;
                }
            }
        }
        if (ferror(in)) {
            box_perror(argv[i]);
            result = 1;
        }
        if (close_it)
            (void)fclose(in);
        {
            int printed = 0;

            if (do_lines) {
                (void)printf("%llu", lines);
                printed = 1;
            }
            if (do_words) {
                (void)printf("%s%llu", printed ? " " : "", words);
                printed = 1;
            }
            if (do_bytes) {
                (void)printf("%s%llu", printed ? " " : "", bytes);
                printed = 1;
            }
            if (argc - first > 1)
                (void)printf(" %s", argv[i]);
            (void)fputc('\n', stdout);
        }
    }
    return result;
}

static int parse_printf_arg(const char *text, long long *value)
{
    if (text == NULL) {
        *value = 0;
        return 0;
    }
    if (box_parse_number(text, value) != 0) {
        if (errno == ERANGE)
            box_error("%s: number out of range", text);
        else
            box_error("%s: invalid number", text);
        return -1;
    }
    return 0;
}

static int printf_write_error(void)
{
    box_write_error();
    return 1;
}

/*
 * One pass over FORMAT, consuming arguments from *argp onwards. Sets *stopp when a
 * \c escape ends all output. Returns 0, 1 after a write or argument error, or the
 * usage status (2) for a malformed format.
 */
static int printf_pass(const char *format, int argc, char **argv, int *argp,
                       int *stopp)
{
    int arg = *argp;
    int stop = 0;

    while (*format != '\0' && !stop) {
        if (*format == '\\') {
            format++;
            if (*format == '\0') {
                if (fputc('\\', stdout) == EOF)
                    return printf_write_error();
                break;
            }
            if (emit_escape(stdout, &format, &stop) != 0)
                return printf_write_error();
            continue;
        }
        if (*format != '%') {
            if (fputc(*format++, stdout) == EOF)
                return printf_write_error();
            continue;
        }
        format++;
        if (*format == '%') {
            format++;
            if (fputc('%', stdout) == EOF)
                return printf_write_error();
            continue;
        }
        {
            char spec[128];
            size_t used = 0;
            char conversion;
            int integer;

            spec[used++] = '%';
            while (*format != '\0' && used + 4 < sizeof spec &&
                   (*format == '-' || *format == '+' || *format == ' ' ||
                    *format == '#' || *format == '0' || *format == '.' ||
                    (*format >= '0' && *format <= '9'))) {
                spec[used++] = *format++;
            }
            if (*format == '*')
                return box_usage("FORMAT [ARG...]");
            while (*format == 'h' || *format == 'l' || *format == 'j' ||
                   *format == 'z' || *format == 't')
                format++;
            conversion = *format++;
            if (conversion == '\0')
                return box_usage("FORMAT [ARG...]");
            integer = conversion == 'd' || conversion == 'i' ||
                      conversion == 'u' || conversion == 'o' ||
                      conversion == 'x' || conversion == 'X';
            if (integer) {
                long long value = 0;
                char fmt[140];

                if (parse_printf_arg(arg < argc ? argv[arg] : NULL, &value) != 0)
                    return 1;
                if (arg < argc)
                    arg++;
                (void)memcpy(fmt, spec, used);
                fmt[used++] = 'l';
                fmt[used++] = 'l';
                fmt[used++] = conversion;
                fmt[used] = '\0';
                if (conversion == 'd' || conversion == 'i') {
                    if (printf(fmt, value) < 0)
                        return printf_write_error();
                } else {
                    if (printf(fmt, (unsigned long long)value) < 0)
                        return printf_write_error();
                }
            } else if (conversion == 's') {
                char fmt[140];
                const char *text = arg < argc ? argv[arg] : "";

                if (arg < argc)
                    arg++;
                (void)memcpy(fmt, spec, used);
                fmt[used++] = 's';
                fmt[used] = '\0';
                if (printf(fmt, text) < 0)
                    return printf_write_error();
            } else if (conversion == 'c') {
                const char *text = arg < argc ? argv[arg] : "";

                if (arg < argc)
                    arg++;
                if (text[0] != '\0') {
                    char fmt[140];

                    (void)memcpy(fmt, spec, used);
                    fmt[used++] = 'c';
                    fmt[used] = '\0';
                    if (printf(fmt, (int)(unsigned char)text[0]) < 0)
                        return printf_write_error();
                }
            } else {
                return box_usage("FORMAT [ARG...]");
            }
        }
    }
    *argp = arg;
    *stopp = stop;
    return 0;
}

/*
 * POSIX printf: the format is reused until every argument is consumed. A pass that
 * consumes no argument (a format without conversions) or a \c escape ends output.
 */
int cmd_printf(int argc, char **argv)
{
    int arg = 2;
    int stop = 0;

    if (argc < 2)
        return box_usage("FORMAT [ARG...]");
    for (;;) {
        int before = arg;
        int status = printf_pass(argv[1], argc, argv, &arg, &stop);

        if (status != 0)
            return status;
        if (stop || arg >= argc || arg == before)
            break;
    }
    if (fflush(stdout) != 0) {
        box_write_error();
        return 1;
    }
    return 0;
}
