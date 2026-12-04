#ifndef SLOPSH_EXPANSION_H
#define SLOPSH_EXPANSION_H

/* Shared by the word expansion files (word.c, param.c, tilde.c); not part of
 * the shell's interface in shell.h. */

#include "shell.h"

/*
 * One scanner both validates a word (expansion == NULL) and expands it.
 * When the word may be globbed, a parallel pattern is built in which every
 * quoted, escaped or expanded byte that is special to sh_match is preceded by
 * a backslash, so only pattern characters written unquoted in the script act.
 */
struct expansion {
    struct sh_state *shell;
    struct sh_space *space;
    char *pattern;                     /* NULL when the word is not globbed */
    size_t pattern_remaining;
    int glob;                          /* an unquoted '*', '?' or '[' was seen */
    int reported;                      /* a diagnostic was already printed */
    int fields;                        /* "$@" may split the word into several fields */
    size_t breaks;                     /* field boundaries ('\0') written so far */
    int saw_list;                      /* "$@" or unquoted $* was expanded */
    int listed;                        /* ... with at least one parameter */
    int other;                         /* anything else contributed to the word */
};

/* How sh_xp_walk reads its text. */
enum {
    XP_BRACED = 1,                     /* the word of ${NAME OP word}: ends at '}' */
    XP_INACTIVE = 2,                   /* inside double quotes: nothing is a pattern */
    XP_SQUOTE_LITERAL = 4,             /* ... and ' is an ordinary character */
    XP_ASSIGNMENT = 8,                 /* tilde expansion also after '=' and ':' */
    XP_ARITH = 16                      /* the text of $((...)): ends at an unmatched ')' */
};

int sh_xp_walk(const char **cursor, struct expansion *expansion,
               struct sh_syntax_error *error, unsigned flags);
int sh_xp_append(struct expansion *expansion, const char *text, size_t length, int active);
int sh_xp_digit(char c);
/* A copy of the parameter's value (malloc'd; "$@" and "$*" joined with spaces),
 * or NULL with *set = 0 when it is unset; NULL with *set = 1 if memory ran out. */
char *sh_xp_value(const struct sh_state *shell, const char *name, size_t length, int *set);
int sh_xp_positionals(struct expansion *expansion, int separate);
/* An expansion error: reported, and a non-interactive shell exits (XCU 2.8.1). */
int sh_xp_fail(struct expansion *expansion);
int sh_xp_unset(struct expansion *expansion, const char *name, size_t length);
/* $NAME into the current word (a `set -u` error if unset). */
int sh_xp_append_value(struct expansion *expansion, const char *name, size_t length);

/* ${NAME}, ${#NAME} and ${NAME OP word} (param.c); *cursor is at '$'. */
int sh_xp_braced(const char **cursor, struct expansion *expansion,
                 struct sh_syntax_error *error, int quoted);
/* Expands `word` on its own (as sh_xp_walk with `flags` reads it) and returns a
 * malloc'd copy; the current word keeps the text only if `keep`. NULL on error. */
char *sh_xp_expand_apart(struct expansion *expansion, const char *word, unsigned flags,
                         int keep);
/* $((...)) (arith.c); *cursor is at '$'. */
int sh_xp_arithmetic(const char **cursor, struct expansion *expansion,
                     struct sh_syntax_error *error);

/* At an unquoted '~' where a tilde-prefix may start (tilde.c): 1 when expanded
 * and *cursor moved past the prefix, 0 to keep '~' literal, -1 on error. */
int sh_xp_tilde(const char **cursor, struct expansion *expansion, unsigned flags);

#endif
