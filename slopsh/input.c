#include "shell.h"
#include "editor.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Reading commands: a script, a `-c` string, the interactive prompt (D-025), or a
 * file read by `.`. Lines are collected until they form a complete command, which
 * is parsed and run before the next line is read.
 */

int sh_poll_prompt(void)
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
        if (events[1].revents != 0)
            return SH_PROMPT_SIGNAL;
        if (events[0].revents != 0)
            return 1;
    }
}

int sh_prompt_signal(struct sh_state *shell, unsigned long received)
{
    if (sh_signals_take_interrupt())
        return SH_INPUT_INTERRUPTED;
    sh_signals_run_traps(shell);
    if (shell->exiting)
        return 0;
    return sh_signals_cancels_input(received) ? SH_INPUT_INTERRUPTED : 1;
}

int sh_await_input(struct sh_state *shell, const char *prompt)
{
    while (sh_poll_prompt() == SH_PROMPT_SIGNAL) {
        unsigned long received = sh_signals_read();
        int ready = sh_prompt_signal(shell, received);
        if (ready != 1)
            return ready;
        /* `set -b`: report a finished job now, then show the prompt again. */
        if (sh_option(SH_OPT_NOTIFY) && sh_signals_child_changed(received) &&
            sh_jobs_notify(shell, "\n") > 0 && prompt != NULL)
            (void)fputs(prompt, stderr);
    }
    return 1;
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
            int ready = sh_await_input(input->shell, input->prompt);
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
        if (read_result == SH_INPUT_INTERRUPTED)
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
static int run_input(struct sh_input *input, struct sh_state *shell, struct sh_editor *edit)
{
    static char plain_text[SH_INPUT_MAX + 1];
    static char line[SH_LINE_MAX + 1];
    char *text = edit == NULL ? plain_text : edit->text;
    int interactive = shell->interactive && input->top_level;
    unsigned ignored_eofs = 0;
    struct sh_syntax_error pending = {0};
    size_t used = 0;
    size_t first_line = 1;
    int shebang = 0;

    for (size_t number = 1; !sh_unwinding(shell); number++) {
        struct sh_prompt prompt = {0};
        if (interactive && used == 0)
            (void)sh_jobs_notify(shell, NULL);
        if (edit != NULL && used == 0) {
            sh_prompt_build(&edit->config, shell, edit->user, &prompt);
            input->prompt = prompt.left;
            input->prompt_right = prompt.right[0] != '\0' ? prompt.right : NULL;
        } else {
            input->prompt = used == 0 ? "slopsh$ " : "> ";
            input->prompt_right = NULL;
        }
        enum line_result result = LINE_NO_EDITOR;
        if (edit != NULL) {
            result = sh_edit_read(edit, shell, input->prompt, input->prompt_right);
            if (result == LINE_NO_EDITOR) {
                if (used != 0)
                    result = LINE_IO_ERROR;
                else {
                    edit = NULL;
                    text = plain_text;
                }
            }
        }
        if (result == LINE_NO_EDITOR) {
            if (interactive && fputs(input->prompt, stderr) == EOF)
                return 1;
            result = read_line(input, line);
        }
        if (result == LINE_INTERRUPTED) {  /* Ctrl-C: drop the command being typed */
            (void)fputc('\n', stderr);
            if (edit != NULL)
                sh_edit_reset(edit);
            used = 0;
            shell->status = 128 + 2;
            shell->last_duration_ms = 0;
            continue;
        }
        /* `set -o ignoreeof`: Ctrl-D at the prompt does not leave the shell; ten in
         * a row do, so a terminal that went away cannot keep it spinning. */
        if (result == LINE_EOF && interactive && !shell->exiting && used == 0 &&
            sh_option(SH_OPT_IGNOREEOF) && ++ignored_eofs < 10) {
            if (edit != NULL)
                sh_edit_reset(edit);
            (void)fputs("\nslopsh: use \"exit\" to leave the shell\n", stderr);
            continue;
        }
        if (result != LINE_EOF)
            ignored_eofs = 0;
        if (result == LINE_EOF) {
            if (used != 0 && !shell->exiting) { /* input ended inside a command */
                if (edit != NULL && (size_t)(pending.where - text) > edit->length)
                    pending.where = text + edit->length;
                report_at(input, first_line, text, &pending);
                shell->status = input->top_level ? 2 : sh_syntax_error_status(shell);
                shell->last_duration_ms = 0;
                input->set_status = 1;
            }
            break;
        }
        if (result == LINE_IO_ERROR) {
            (void)fprintf(stderr, "slopsh: %s: %s\n", input->label, strerror(errno));
            return 1;
        }

        const char *message = NULL;
        size_t length = edit != NULL ? edit->length : strlen(line);
        if (edit != NULL) {
            if (used == 0)
                first_line = number;
            number = first_line;
            for (size_t i = 0; i < length; i++)
                number += text[i] == '\n';
        } else if (result == LINE_OK && sh_option(SH_OPT_VERBOSE)) {
            (void)fprintf(stderr, "%s\n", line);
        }
        if (result == LINE_TOO_LONG)
            message = "line too long";
        else if (result == LINE_NUL)
            message = "NUL byte in input";
        else if (!interactive && (number == 1 || (number == 2 && shebang)) &&
                 !supported_version(line))
            message = "unsupported Slopsh language version";
        else if (edit == NULL && used + (used != 0) + length > SH_INPUT_MAX)
            message = "command too long";
        if (edit == NULL && number == 1)
            shebang = line[0] == '#' && line[1] == '!';

        if (message == NULL) {
            if (edit != NULL) {
                used = length;
            } else {
                if (used == 0)
                    first_line = number;
                else
                    text[used++] = '\n';
                memcpy(text + used, line, length + 1);
                used += length;
            }

            struct sh_syntax_error error = {0};
            struct sh_pipeline *list;
            struct sh_source *source = sh_source_new(text, used);
            if (source == NULL) {
                (void)fprintf(stderr, "slopsh: %s: %s\n", input->label, strerror(errno));
                return 1;
            }
            if (sh_parse(source->text, &source->arena, &list, &error) == 0) {
                if (edit != NULL) {
                    if (sh_option(SH_OPT_VERBOSE))
                        (void)fprintf(stderr, "%s\n", text);
                    if (list != NULL)
                        sh_history_add(&edit->history, text);
                    sh_edit_reset(edit);
                }
                used = 0;
                struct sh_source *outer = sh_current_source;
                sh_current_source = source;
                if (list != NULL) {        /* a comment or blank line runs nothing */
                    input->set_status = 1;
                    long started = interactive ? sh_prompt_monotonic_ms() : -1;
                    /* `set -n` checks syntax only; an interactive shell ignores it. */
                    if (interactive || !sh_option(SH_OPT_NOEXEC))
                        sh_execute(shell, list);
                    if (interactive) {
                        long ended = sh_prompt_monotonic_ms();
                        shell->last_duration_ms = started >= 0 && ended >= started
                            ? (unsigned long)(ended - started) : 0;
                    }
                }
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
                if (edit == NULL || sh_edit_continue(edit) == 0)
                    continue;
                report(input, number, 1, "command too long");
            } else {
                if (edit != NULL) {
                    if (sh_option(SH_OPT_VERBOSE))
                        (void)fprintf(stderr, "%s\n", text);
                    sh_history_add(&edit->history, text);
                }
                report_at(input, first_line, text, &error);
            }
        } else {
            report(input, number, 1, message);
        }
        if (edit != NULL)
            sh_edit_reset(edit);
        used = 0;
        shell->status = 2;
        shell->last_duration_ms = 0;
        input->set_status = 1;
        if (!interactive) {
            if (!input->top_level)
                shell->status = sh_syntax_error_status(shell);
            break;
        }
    }
    return shell->status;
}

int sh_run_input(struct sh_input *input, struct sh_state *shell)
{
    struct sh_editor *edit = NULL;
    if (shell->interactive && input->top_level) {
        const char *term = sh_getvar(shell, "TERM");
        if (term != NULL && *term != '\0' && strcmp(term, "dumb") != 0 &&
            tcgetpgrp(0) == getpgrp()) {
            edit = calloc(1, sizeof *edit);
            if (edit != NULL) {
                const char *home = sh_editor_home(shell);
                sh_prompt_user(edit->user, sizeof edit->user);
                sh_editor_config_load(&edit->config, home);
                sh_history_init(&edit->history, home);
                sh_edit_reset(edit);
            }
        }
    }
    int status = run_input(input, shell, edit);
    if (edit != NULL) {
        sh_history_free(&edit->history);
        free(edit);
    }
    return status;
}
