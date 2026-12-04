#include "shell.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct input {
    struct sh_state *shell;
    const char *text;
    const char *label;
    int fd;
    unsigned char buffer[4096];
    size_t position;
    size_t length;
};

enum line_result {
    LINE_OK, LINE_EOF, LINE_IO_ERROR, LINE_TOO_LONG, LINE_NUL, LINE_INTERRUPTED
};

enum { INPUT_INTERRUPTED = -2 };

/*
 * At an interactive prompt, waits for input or a signal. Trap actions run while
 * waiting; Ctrl-C (SIGINT) cancels the input. Returns 1 when input is ready, 0 if a
 * trap action ran `exit`, or INPUT_INTERRUPTED.
 */
static int await_input(struct sh_state *shell)
{
    int fd = sh_signals_fd();
    if (fd < 0)
        return 1;
    for (;;) {
        struct pollfd events[2] = {{0, POLLIN, 0}, {fd, POLLIN, 0}};
        if (poll(events, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return 1;                  /* let read() report the problem */
        }
        if (events[1].revents != 0) {
            unsigned long received = sh_signals_read();
            if (sh_signals_take_interrupt())
                return INPUT_INTERRUPTED;
            sh_signals_run_traps(shell);
            if (shell->exiting)
                return 0;
            if (sh_signals_cancels_input(received))
                return INPUT_INTERRUPTED;
        }
        if (events[0].revents != 0)
            return 1;
    }
}

/* When commands come from fd 0, avoid stdio read-ahead: children share fd 0. */
static int input_byte(struct input *input, unsigned char *byte)
{
    if (input->text != NULL) {
        if (*input->text == '\0')
            return 0;
        *byte = (unsigned char)*input->text++;
        return 1;
    }
    ssize_t count;
    if (input->fd == 0) {
        if (input->shell->interactive) {
            int ready = await_input(input->shell);
            if (ready != 1)
                return ready;
        }
        do {
            count = read(0, byte, 1);
        } while (count < 0 && errno == EINTR);
        return (int)count;
    }
    if (input->position == input->length) {
        do {
            count = read(input->fd, input->buffer, sizeof input->buffer);
        } while (count < 0 && errno == EINTR);
        if (count <= 0)
            return (int)count;
        input->position = 0;
        input->length = (size_t)count;
    }
    *byte = input->buffer[input->position++];
    return 1;
}

static enum line_result read_line(struct input *input, char *line)
{
    size_t length = 0;
    enum line_result invalid = LINE_OK;

    for (;;) {
        unsigned char byte;
        int read_result = input_byte(input, &byte);
        if (read_result == INPUT_INTERRUPTED)
            return LINE_INTERRUPTED;
        if (read_result < 0)
            return LINE_IO_ERROR;
        if (read_result == 0 && length == 0 && invalid == LINE_OK)
            return LINE_EOF;
        if (read_result == 0 || byte == '\n')
            break;
        if (invalid != LINE_OK)
            continue;
        if (byte == '\0')
            invalid = LINE_NUL;
        else if (length == SH_LINE_MAX)
            invalid = LINE_TOO_LONG;
        else
            line[length++] = (char)byte;
    }
    line[length] = '\0';
    return invalid;
}

static const char *skip_blanks(const char *text)
{
    while (*text == ' ' || *text == '\t')
        text++;
    return text;
}

static int supported_version(const char *line)
{
    static const char marker[] = "slopsh-version";
    if (*line != '#')
        return 1;
    const char *version = skip_blanks(line + 1);
    for (size_t i = 0; i < sizeof marker - 1; i++, version++) {
        if (tolower((unsigned char)*version) != marker[i])
            return 1;
    }
    if (*version != ':' && *version != ' ' && *version != '\t' && *version != '\0')
        return 1;                      /* A different comment word. */
    version = skip_blanks(version);
    if (*version == ':')
        version = skip_blanks(version + 1);
    return *version == '1' && *skip_blanks(version + 1) == '\0';
}

static void report(const struct input *input, size_t line, size_t column, const char *message)
{
    (void)fprintf(stderr, "slopsh: %s:%zu:%zu: %s\n", input->label, line, column, message);
}

/* Reports a syntax error at its physical line and byte column. */
static void report_at(const struct input *input, size_t first_line, const char *text,
                      const struct sh_syntax_error *error)
{
    size_t line = first_line;
    const char *line_start = text;
    for (const char *p = text; p < error->where; p++) {
        if (*p == '\n') {
            line++;
            line_start = p + 1;
        }
    }
    report(input, line, (size_t)(error->where - line_start) + 1, error->message);
}

/*
 * Reads physical lines until they form a complete command, then parses and runs
 * it. A syntax error discards the whole command.
 */
static int run_input(struct input *input, struct sh_state *shell)
{
    static char text[SH_INPUT_MAX + 1];
    char line[SH_LINE_MAX + 1];
    struct sh_syntax_error pending = {0};
    size_t used = 0;
    size_t first_line = 1;
    int shebang = 0;

    for (size_t number = 1; !shell->exiting; number++) {
        if (shell->interactive && used == 0)
            sh_jobs_notify(shell);
        if (shell->interactive && fputs(used == 0 ? "slopsh$ " : "> ", stderr) == EOF)
            return 1;
        enum line_result result = read_line(input, line);
        if (result == LINE_INTERRUPTED) {  /* Ctrl-C: drop the command being typed */
            (void)fputc('\n', stderr);
            used = 0;
            shell->status = 128 + 2;
            continue;
        }
        if (result == LINE_EOF) {
            if (used != 0) {           /* the input ended inside a command */
                report_at(input, first_line, text, &pending);
                shell->status = 2;
            }
            break;
        }
        if (result == LINE_IO_ERROR) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", input->label, strerror(errno));
            return 1;
        }

        const char *message = NULL;
        size_t length = strlen(line);
        if (result == LINE_TOO_LONG)
            message = "line too long";
        else if (result == LINE_NUL)
            message = "NUL byte in input";
        else if (!shell->interactive && (number == 1 || (number == 2 && shebang)) &&
                 !supported_version(line))
            message = "unsupported Slopsh language version";
        else if (used + (used != 0) + length > SH_INPUT_MAX)
            message = "command too long";
        if (number == 1)
            shebang = line[0] == '#' && line[1] == '!';

        if (message == NULL) {
            if (used == 0)
                first_line = number;
            else
                text[used++] = '\n';
            memcpy(text + used, line, length + 1);
            used += length;

            struct sh_syntax_error error = {0};
            struct sh_pipeline *list;
            struct sh_source *source = sh_source_new(text, used);
            if (source == NULL) {
                (void)fprintf(stderr, "slopsh: %s: %s\n", input->label, strerror(errno));
                return 1;
            }
            if (sh_parse(source->text, &source->arena, &list, &error) == 0) {
                used = 0;
                sh_current_source = source;
                sh_execute(shell, list);
                sh_current_source = NULL;
                if (shell->interrupted) {
                    shell->interrupted = 0;
                    shell->status = 128 + 2;
                }
                sh_source_release(source);
                continue;
            }
            /* Error positions refer to the source copy of the text. */
            error.where = text + (error.where - source->text);
            sh_source_release(source);
            if (error.incomplete) {
                pending = error;
                continue;
            }
            report_at(input, first_line, text, &error);
        } else {
            report(input, number, 1, message);
        }
        used = 0;
        shell->status = 2;
        if (!shell->interactive)
            break;
    }
    return shell->status;
}

static void usage(FILE *stream)
{
    (void)fputs("usage: slopsh [-c command [name [arg ...]] | [--] script [arg ...]]\n",
                stream);
}

int main(int argc, char **argv)
{
    struct sh_state shell = {.name = argc > 0 ? argv[0] : "slopsh"};
    struct input input = {.shell = &shell, .label = "stdin"};
    const char *script = NULL;
    int first_arg = 1;

    if (argc > 1 && strcmp(argv[1], "-c") == 0 && argc > 2) {
        input.text = argv[2];
        input.label = "-c";
        first_arg = 3;
        if (first_arg < argc)
            shell.name = argv[first_arg++];
    } else if (argc > 1 && strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    } else if (argc > 1 && strcmp(argv[1], "--version") == 0) {
        return puts("Slopsh (language version 1)") == EOF ? 1 : 0;
    } else {
        int end_options = argc > 1 && strcmp(argv[1], "--") == 0;
        if (end_options)
            first_arg++;
        if (first_arg < argc) {
            script = argv[first_arg++];
            if (!end_options && script[0] == '-') {
                usage(stderr);
                return 2;
            }
        } else {
            shell.interactive = sh_is_terminal(0) && sh_is_terminal(2);
        }
    }

    shell.pid = getpid();
    if (shell.pid < 0) {
        (void)fprintf(stderr, "slopsh: getpid: %s\n", strerror(errno));
        return 1;
    }
    if (sh_signals_init(shell.interactive) < 0)
        return 1;
    sh_jobs_init(&shell);
    if (script != NULL) {
        input.label = script;
        input.fd = open(script, O_RDONLY | O_CLOEXEC);
        if (input.fd >= 0)
            input.fd = sh_move_fd(input.fd, SH_FD_MAX + 1);
        if (input.fd < 0) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", input.label, strerror(errno));
            return 1;
        }
        shell.name = script;
    }
    if (first_arg < argc) {
        shell.positionals = argv + first_arg;
        shell.positional_count = (size_t)(argc - first_arg);
    }
    int status = sh_signals_exit(&shell, run_input(&input, &shell));
    sh_jobs_finish();
    if (input.fd != 0 && close(input.fd) < 0) {
        (void)fprintf(stderr, "slopsh: %s: close: %s\n", input.label, strerror(errno));
        if (status == 0)
            status = 1;
    }
    sh_free_functions(&shell);
    sh_freevars(&shell);
    return status;
}
