#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Functions keep a reference to the source they were defined in, so their
 * syntax tree stays valid. A running call holds its own reference, so a
 * function may be redefined, even by itself, while it runs.
 *
 * `local` gives a variable dynamic scope: its previous value and export state
 * are saved in the call frame and restored when the function returns.
 */

struct sh_function {
    struct sh_function *next;
    char *name;
    const struct sh_command *body;
    struct sh_source *source;
};

struct sh_saved_variable {
    struct sh_saved_variable *next;
    char *name;
    char *value;                       /* NULL if it was unset */
    int exported;
};

struct sh_function *sh_find_function(const struct sh_state *shell, const char *name)
{
    for (struct sh_function *function = shell->functions; function != NULL;
         function = function->next) {
        if (strcmp(function->name, name) == 0)
            return function;
    }
    return NULL;
}

int sh_define_function(struct sh_state *shell, const struct sh_command *definition,
                       struct sh_source *source)
{
    const struct sh_word *word = &definition->words[0];
    char *name = malloc(word->length + 1);

    if (name == NULL || source == NULL) {
        free(name);
        (void)fprintf(stderr, "slopsh: function definition: %s\n", strerror(ENOMEM));
        return 1;
    }
    memcpy(name, word->text, word->length);
    name[word->length] = '\0';
    if (sh_builtin_kind(name) == SH_SPECIAL_BUILTIN) {
        (void)fprintf(stderr, "slopsh: %s: a special builtin cannot be redefined\n", name);
        free(name);
        return 1;
    }
    struct sh_function *function = sh_find_function(shell, name);
    if (function == NULL) {
        function = malloc(sizeof *function);
        if (function == NULL) {
            free(name);
            (void)fprintf(stderr, "slopsh: function definition: %s\n", strerror(errno));
            return 1;
        }
        function->name = name;
        function->next = shell->functions;
        shell->functions = function;
    } else {
        free(name);
        sh_source_release(function->source);
    }
    sh_source_hold(source);
    function->source = source;
    function->body = definition->function_body;
    return 0;
}

/* A variable made readonly while saved loses the mark: it was the saved one. */
void sh_restore_variables(struct sh_state *shell, struct sh_local_frame *frame)
{
    while (frame->saved != NULL) {
        struct sh_saved_variable *saved = frame->saved;
        frame->saved = saved->next;
        int result = sh_restore_variable(shell, saved->name, saved->value, saved->exported);
        if (result < 0)
            (void)fprintf(stderr, "slopsh: restore %s: %s\n", saved->name, strerror(errno));
        free(saved->name);
        free(saved->value);
        free(saved);
    }
}

int sh_call_function(struct sh_state *shell, struct sh_function *function, char **argv)
{
    if (shell->call_depth == SH_CALL_DEPTH_MAX || shell->exec_depth == SH_EXEC_DEPTH_MAX) {
        (void)fprintf(stderr, "slopsh: %s: function calls nested too deeply\n", argv[0]);
        shell->aborting = 1;
        return 1;
    }
    /* argv lives in the shared argument buffer, which the body reuses. */
    size_t count = 0;
    size_t total = 0;
    while (argv[count + 1] != NULL)
        total += strlen(argv[++count]) + 1;
    char **arguments = malloc((count + 1) * sizeof *arguments + total);
    if (arguments == NULL) {
        (void)fprintf(stderr, "slopsh: %s: %s\n", argv[0], strerror(errno));
        return 1;
    }
    char *text = (char *)(arguments + count + 1);
    for (size_t i = 0; i < count; i++) {
        size_t length = strlen(argv[i + 1]) + 1;
        arguments[i] = memcpy(text, argv[i + 1], length);
        text += length;
    }
    arguments[count] = NULL;

    struct sh_source *source = function->source;
    struct sh_source *caller_source = sh_current_source;
    char **caller_positionals = shell->positionals;
    char **caller_block = shell->positional_block;
    size_t caller_count = shell->positional_count;
    unsigned caller_loops = shell->loop_depth;
    struct sh_local_frame frame = {shell->frame, NULL};

    sh_source_hold(source);
    sh_current_source = source;
    shell->positionals = arguments;
    shell->positional_block = NULL;
    shell->positional_count = count;
    shell->loop_depth = 0;
    shell->frame = &frame;
    shell->call_depth++;
    shell->exec_depth++;

    int status = sh_execute_command(shell, function->body, 0);

    shell->call_depth--;
    shell->exec_depth--;
    shell->frame = frame.outer;
    sh_restore_variables(shell, &frame);
    shell->loop_depth = caller_loops;
    free(shell->positional_block);     /* from a `set` in the body */
    shell->positional_block = caller_block;
    shell->positional_count = caller_count;
    shell->positionals = caller_positionals;
    shell->returning = 0;
    sh_current_source = caller_source;
    sh_source_release(source);
    free(arguments);
    return status;
}

/* Returns 1 if the variable is already saved in this frame, else saves it.
 * GCC's analyzer cannot follow the node into the caller's frame list, which
 * sh_restore_variables frees when the frame ends. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
int sh_save_variable(struct sh_state *shell, struct sh_local_frame *frame, const char *name)
{
    for (struct sh_saved_variable *saved = frame->saved; saved != NULL; saved = saved->next) {
        if (strcmp(saved->name, name) == 0)
            return 1;
    }
    const char *value = sh_getvar(shell, name);
    char *name_copy = strdup(name);
    char *value_copy = value == NULL ? NULL : strdup(value);
    struct sh_saved_variable *saved = malloc(sizeof *saved);
    if (name_copy == NULL || (value != NULL && value_copy == NULL) || saved == NULL) {
        free(name_copy);
        free(value_copy);
        free(saved);
        return -1;
    }
    saved->exported = getenv(name) != NULL;
    saved->name = name_copy;
    saved->value = value_copy;
    saved->next = frame->saved;
    frame->saved = saved;
    return 0;
}
#pragma GCC diagnostic pop

/* `local NAME[=VALUE]...`: without a value, a newly local variable starts
 * unset; declaring it local again in the same call keeps its value. */
int sh_local(struct sh_state *shell, char **argv)
{
    if (shell->frame == NULL) {
        (void)fputs("slopsh: local: not in a function\n", stderr);
        return 2;
    }
    if (argv[1] == NULL) {
        (void)fputs("slopsh: usage: local NAME[=VALUE] ...\n", stderr);
        return 2;
    }
    for (size_t i = 1; argv[i] != NULL; i++) {
        char *equals = strchr(argv[i], '=');
        if (equals != NULL)
            *equals = '\0';
        if (!sh_valid_name(argv[i])) {
            (void)fprintf(stderr, "slopsh: %s: invalid variable name\n", argv[i]);
            return 2;
        }
        /* Checked first: saving it would drop the mark when the call returns. */
        if (sh_is_readonly(shell, argv[i])) {
            (void)sh_readonly_error(argv[i]);
            return 1;
        }
        int result = sh_save_variable(shell, shell->frame, argv[i]);
        if (result >= 0 && equals != NULL)
            result = sh_setvar(shell, argv[i], equals + 1, 0);
        else if (result == 0)
            result = sh_unsetvar(shell, argv[i]);
        if (result < 0) {
            (void)fprintf(stderr, "slopsh: local %s: %s\n", argv[i], strerror(errno));
            return 1;
        }
    }
    return 0;
}

void sh_free_functions(struct sh_state *shell)
{
    while (shell->functions != NULL) {
        struct sh_function *function = shell->functions;
        shell->functions = function->next;
        sh_source_release(function->source);
        free(function->name);
        free(function);
    }
}
