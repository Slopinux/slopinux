#include "shell.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/*
 * Reading commands: a script, a `-c` string, the interactive prompt (D-025), or a
 * file read by `.`. Lines are collected until they form a complete command, which
 * is parsed and run before the next line is read.
 */

enum line_result {
    LINE_OK, LINE_EOF, LINE_IO_ERROR, LINE_TOO_LONG, LINE_NUL, LINE_INTERRUPTED
};

enum { INPUT_INTERRUPTED = -2 };

/*
 * At an interactive prompt, waits for input or a signal. Trap actions run while
 * waiting; Ctrl-C (SIGINT) cancels the input. Returns 1 when input is ready, 0 if a
 * trap action ran `exit`, or INPUT_INTERRUPTED.
 */
static int await_input(struct sh_input *input)
{
    struct sh_state *shell = input->shell;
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
            /* `set -b`: report a finished job now, then show the prompt again. */
            if (sh_option(SH_OPT_NOTIFY) && sh_signals_child_changed(received) &&
                sh_jobs_notify(shell, "\n") > 0 && input->prompt != NULL)
                (void)fputs(input->prompt, stderr);
        }
        if (events[0].revents != 0)
            return 1;
    }
}

/* When commands come from fd 0, avoid stdio read-ahead: children share fd 0. */
static int input_byte(struct sh_input *input, unsigned char *byte)
{
    if (input->text != NULL) {
        if (*input->text == '\0')
            return 0;
        *byte = (unsigned char)*input->text++;
        return 1;
    }
    ssize_t count;
    if (input->fd == 0) {
        if (input->top_level && input->shell->interactive) {
            int ready = await_input(input);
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

static enum line_result read_line(struct sh_input *input, char *line)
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

static void report(const struct sh_input *input, size_t line, size_t column, const char *message)
{
    (void)fprintf(stderr, "slopsh: %s:%zu:%zu: %s\n", input->label, line, column, message);
}

/* Reports a syntax error at its physical line and byte column. */
static void report_at(const struct sh_input *input, size_t first_line, const char *text,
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
/*
 * `.` runs this again inside a command; the static buffers are safe because a
 * command is copied into its own source before it runs.
 */
int sh_run_input(struct sh_input *input, struct sh_state *shell)
{
    static char text[SH_INPUT_MAX + 1];
    static char line[SH_LINE_MAX + 1];
    int interactive = shell->interactive && input->top_level;
    unsigned ignored_eofs = 0;
    struct sh_syntax_error pending = {0};
    size_t used = 0;
    size_t first_line = 1;
    int shebang = 0;

    for (size_t number = 1; !sh_unwinding(shell); number++) {
        if (interactive && used == 0)
            (void)sh_jobs_notify(shell, NULL);
        input->prompt = used == 0 ? "slopsh$ " : "> ";
        if (interactive && fputs(input->prompt, stderr) == EOF)
            return 1;
        enum line_result result = read_line(input, line);
        if (result == LINE_INTERRUPTED) {  /* Ctrl-C: drop the command being typed */
            (void)fputc('\n', stderr);
            used = 0;
            shell->status = 128 + 2;
            continue;
        }
        /* `set -o ignoreeof`: Ctrl-D at the prompt does not leave the shell; ten in
         * a row do, so a terminal that went away cannot keep it spinning. */
        if (result == LINE_EOF && interactive && used == 0 &&
            sh_option(SH_OPT_IGNOREEOF) && ++ignored_eofs < 10) {
            (void)fputs("\nslopsh: use \"exit\" to leave the shell\n", stderr);
            continue;
        }
        if (result != LINE_EOF)
            ignored_eofs = 0;
        if (result == LINE_EOF) {
            if (used != 0) {           /* the input ended inside a command */
                report_at(input, first_line, text, &pending);
                shell->status = input->top_level ? 2 : sh_syntax_error_status(shell);
                input->set_status = 1;
            }
            break;
        }
        if (result == LINE_IO_ERROR) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", input->label, strerror(errno));
            return 1;
        }

        const char *message = NULL;
        size_t length = strlen(line);
        if (result == LINE_OK && sh_option(SH_OPT_VERBOSE))   /* `set -v` */
            (void)fprintf(stderr, "%s\n", line);
        if (result == LINE_TOO_LONG)
            message = "line too long";
        else if (result == LINE_NUL)
            message = "NUL byte in input";
        else if (!interactive && (number == 1 || (number == 2 && shebang)) &&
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
                struct sh_source *outer = sh_current_source;
                sh_current_source = source;
                if (list != NULL)          /* a comment or blank line runs nothing */
                    input->set_status = 1;
                /* `set -n` checks syntax only; an interactive shell ignores it. */
                if (interactive || !sh_option(SH_OPT_NOEXEC))
                    sh_execute(shell, list);
                sh_current_source = outer;
                if (input->top_level && shell->interrupted) {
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
        input->set_status = 1;
        if (!interactive) {
            if (!input->top_level)
                shell->status = sh_syntax_error_status(shell);
            break;
        }
    }
    return shell->status;
}

